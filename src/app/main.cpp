#include <SDL3/SDL.h>
#include <algorithm>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif
#include <bit>
#include <SDL3/SDL_vulkan.h>

#include <chrono>
#include <future>
#include <cmath>
#include <climits>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include "app/app_paths.h"
#include "app/bloknet_ui.h"
#include "app/console_ui.h"
#include "app/cpuid_guard.h"
#include "app/craft_ui.h"
#include "app/crash_log.h"
#include "app/hud_ui.h"
#include "app/save_slot.h"
#include "app/settings_ui.h"
#include "core/math.h"
#include "game/mob_table.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "core/tick.h"
#include "core/watch.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/ai.h"
#include "game/patrol.h"
#include "game/encumbrance.h"
#include "game/door.h"
#include "game/door_crowd.h"
#include "game/room.h"
#include "game/settle.h"
#include "game/room_supply.h"
#include "game/place.h"
#include "game/serve.h"
#include "game/serve_step.h"
#include "game/sound_cue.h"
#include "game/prop_verb.h"
#include "game/prop_light.h"
#include "game/guide.h"
#include "game/guide_step.h"
#include "game/sight_probe.h"
#include "game/steer_probe.h"
#include "game/focus.h"
#include "sim/camera.h"
#include "game/embody.h"
#include "game/embody_player.h"
#include "game/impact.h"
#include "game/xp.h"
#include "game/elevator.h"
#include "game/console.h"
#include "game/fast_travel.h"
#include "game/keybind.h"
#include "game/floor_catalog.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/macro_sim.h"
#include "game/mob_spawn.h"
#include "game/needs.h"
#include "game/needs_step.h"
#include "game/network.h"
#include "game/rumour.h"
#include "game/speech.h"
#include "game/samosbor.h"
#include "game/barter.h"
#include "game/conversation.h"
#include "game/desire.h"
#include "game/economy.h"
#include "game/craft.h"
#include "game/condition.h"
#include "game/growth.h"
#include "game/container.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/rpg.h"
#include "game/save.h"
#include "game/faction_relations.h"
#include "game/prey.h"
#include "game/witness.h"
#include "game/loot.h"
#include "game/loot_probe.h"
#include "game/floor_crates.h"
#include "game/ranged_pick.h"
#include "game/weapon_table.h"
#include "game/event_bus.h"
#include "game/flicker.h"
#include "game/equip_light.h"
#include "game/input_steer.h"
#include "game/light_bake.h"
#include "game/interactor.h"
#include "game/prop_system.h"
#include "game/floor_dress.h"
#include "game/geom_writer.h"
#include "game/mask_churn.h"
#include "game/body_pose.h"
#include "game/body_pose_step.h"
#include "game/look.h"
#include "game/look_step.h"
#include "game/perceive.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/session.h"
#include "game/noise.h"
#include "game/wander.h"
#include "game/npc_pool.h"
#include "input/input.h"
#include "render/body_instances.h"
#include "render/material_textures.h"
#include "render/material_table.h"
#include "render/gpu_medium_pass.h"
#include "world/material_props.h"
#include "world/medium.h"
#include "world/surface.h"
#include "render/verlet_pass.h"
#include "render/prop_pass.h"

#include "render/gpu_timer.h"
#include "render/gpu_light_grid.h"
#include "core/prof.h"
#include "core/table_guard.h"

#include "render/gpu_cull_pass.h"
#include "app/ui_shell.h"
#include "audio/audio_system.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"
#include "render/intro_ui.h"
#include "render/conversation_ui.h"
#include "render/journal_ui.h"
#include "render/inventory_ui.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h"
#include "render/vk_swapchain.h"
#include "render/voxel_mirror.h"
#include "render/raymarch_pass.h"
#include "render/screenshot.h"
#include "sim/camera.h"
#include "sim/controller.h"
#include "sim/diffusion.h"
#include "sim/physics.h"
#include "sim/presence.h"
#include "sim/rigid.h"
#include "world/destruct.h"
#include "world/floor_awaken.h"
#include "world/stain.h"
#include "world/level_stack.h"
#include "game/rebake.h"

using namespace giga;

namespace {

// Which binary is this? NDEBUG is the one thing every optimized CMake
// configuration defines and Debug does not, so it needs no CMake cooperation.
#ifdef NDEBUG
constexpr const char* kBuildKind = "optimized";
#else
constexpr const char* kBuildKind = "DEBUG — NO OPTIMIZATION, ~10x slower sim";
#endif

constexpr int kWinW = 1280;
constexpr int kWinH = 720;

// Доля AO на прямом свете (ambient затеняется весь); 0.65 — контактная тень, но не пещера
constexpr float kAoDirect = 0.65f;
// Самосбор сжимает дальность тумана, а не красит его: туман в чёрное прячет шов тора
constexpr float kSamosborFogSqueeze = 0.34f;

static std::vector<game::BakedLight> g_bakedFloorLights;
static game::EmitterField g_emitterField;
static game::MobileEmitterField g_mobileEmitterField;
static game::EmitterClusters g_emitterClusters;

static void light_log(const char* fmt, ...) {
    static const bool on = [] {
        const char* e = std::getenv("GIGA_LIGHT_LOG");
        return e && std::atol(e) != 0;
    }();
    if (!on) return;
    std::FILE* f = giga::app::fopen_utf8(
        giga::app::app_paths().light_debug_log_file(), "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(f, fmt, ap);
    va_end(ap);
    std::fclose(f);
}

// Файл открывается на каждую строку: открытый дескриптор при падении теряет хвост лога
static void soak_log(const char* fmt, ...) {
    static const bool on = [] {
        const char* e = std::getenv("GIGA_SOAK");
        return e == nullptr || std::atol(e) != 0;
    }();
    if (!on) return;
    std::FILE* f =
        giga::app::fopen_utf8(giga::app::app_paths().soak_log_file(), "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(f, fmt, ap);
    va_end(ap);
    std::fclose(f);
}

// 3600 / 5 = 720 строк за час: читается глазами, а утечка видна наклоном, не двумя точками
constexpr double kSoakPeriodSec = 5.0;
constexpr float kSoakBigFrameMs = 120.0f;

static game::LampTable g_lampTable;
static std::vector<gpu::GpuPointLight> g_staticLightBase;
static std::vector<std::uint32_t> g_bakedLightSlots; // слот на кластер бейка
static std::vector<std::pair<std::uint32_t, std::uint32_t>> g_bakedSlotById;
// Мёртвый слот отдаётся новой лампе лишь после свапа бейка видимости, иначе светит в чужие клетки
static constexpr std::uint32_t kSlotAlive = 0xFFFFFFFFu;
static std::vector<std::uint32_t> g_slotDeadGen;
static std::uint32_t g_lightVisTableGen = 0;
static std::uint32_t g_staticTableGen = 0;
static std::uint32_t g_lightTableUploadedGen = 0;

// Швы game <-> render, которые обязаны совпадать (game render не видит):
// сетка бейка видимости = светосетка рендера; «нет слота» — одно значение.
static_assert(gpu::kGridDimX == game::kLightVisDim &&
                  gpu::kGridDimY == game::kLightVisDim &&
                  gpu::kGridDimZ == game::kLightVisDim,
              "бейк видимости и светосетка рендера обязаны жить в одной сетке");
static_assert(gpu::kGridCellMeters == game::kLightVisCellM,
              "клетка светосетки: рендер и бейк разошлись");
static_assert(game::kNoLightSlot == gpu::kNoLightSlot,
              "сентинель «нет слота» обязан быть одним значением");

static bool skip_pass(const char* name) {
    static const std::string list = [] {
        const char* e = std::getenv("GIGA_SKIP");
        std::string s = e ? e : "";
        if (!s.empty())
            std::fprintf(stderr, "[skip] GIGA_SKIP=%s — measuring, not playing\n",
                         s.c_str());
        return s;
    }();
    return list.find(name) != std::string::npos;
}

static float march_measure_mode() {
    static const float mode = [] {
        const char* e = std::getenv("GIGA_MARCH");
        if (!e || !*e) return 0.0f;
        const float m = std::strcmp(e, "opaque") == 0 ? 1.0f : 0.0f;
        std::fprintf(stderr,
                     m == 0.0f
                         ? "[march] GIGA_MARCH=%s — ИМЯ НЕ ОПОЗНАНО, играем\n"
                         : "[march] GIGA_MARCH=%s — measuring, not playing\n",
                     e);
        return m;
    }();
    return mode;
}

static float march_fog_mul() {
    static const float mul = [] {
        const char* e = std::getenv("GIGA_FOGMUL");
        if (!e || !*e) return 1.0f;
        const float m = static_cast<float>(std::atof(e));
        std::fprintf(stderr, "[march] GIGA_FOGMUL=%.3f — measuring, not playing\n",
                     m);
        return m > 0.0f ? m : 1.0f;
    }();
    return mul;
}

static void rebuild_static_light_table(Registry& reg, LayerId layer,
                                       bool reset,
                                       const game::NetworkField* net = nullptr,
                                       std::uint64_t simTick = 0u) {
    static const std::uint32_t kBudget = [] {
        const char* e = std::getenv("GIGA_LIGHT_BUDGET");
        const long v = e ? std::atol(e) : 0;
        return (v > 0 && v < static_cast<long>(gpu::kRootLights))
                   ? static_cast<std::uint32_t>(v)
                   : gpu::kRootLights;
    }();
    if (reset) {
        g_lampTable.lamps.clear();
        g_lampTable.base.clear();
        g_lampTable.hands.clear();
        g_staticLightBase.clear();
        g_bakedSlotById.clear();
        g_slotDeadGen.clear();
    }
    g_slotDeadGen.resize(g_lampTable.lamps.size(), kSlotAlive);
    g_bakedLightSlots.clear();
    std::vector<std::uint8_t> confirmed(g_lampTable.lamps.size(), 0);
    std::uint32_t budgetDropped = 0;
    std::uint32_t recycleCursor = 0;
    const auto take_dead_slot = [&]() -> std::uint32_t {
        for (; recycleCursor < g_lampTable.lamps.size(); ++recycleCursor) {
            const std::uint32_t i = recycleCursor;
            if (confirmed[i] || g_slotDeadGen[i] == kSlotAlive) continue;
            if (g_slotDeadGen[i] >= g_lightVisTableGen) continue; // списки живы
            ++recycleCursor;
            return i;
        }
        return game::kNoLightSlot;
    };
    const auto put_lamp = [&](std::uint32_t slot, const vec3& pos, float radiusM,
                              const vec3& color, float baseLevel) -> std::uint32_t {
        if (slot >= g_lampTable.lamps.size()) slot = take_dead_slot();
        if (slot >= g_lampTable.lamps.size()) {
            if (g_lampTable.lamps.size() >= kBudget) {
                ++budgetDropped;
                return game::kNoLightSlot;
            }
            slot = static_cast<std::uint32_t>(g_lampTable.lamps.size());
            g_lampTable.lamps.emplace_back();
            g_lampTable.base.push_back(0.0f);
            g_staticLightBase.emplace_back();
            g_slotDeadGen.push_back(kSlotAlive);
            confirmed.push_back(0);
        }
        g_lampTable.lamps[slot] = {pos, radiusM, color};
        g_lampTable.base[slot] = baseLevel;
        gpu::GpuPointLight& base = g_staticLightBase[slot];
        base.posRadius = vec4{pos.x, pos.y, pos.z, radiusM};
        base.colorIntensity = vec4{color.x, color.y, color.z, 0.0f};
        // w = -2: сентинель «омни» (см. add_light). Конусные статики появятся
        // вместе с первым конусным пропом — биннинг конус всё равно не режет.
        base.dirCone = vec4{0.0f, 0.0f, 1.0f, -2.0f};
        confirmed[slot] = 1;
        g_slotDeadGen[slot] = kSlotAlive;
        return slot;
    };
    auto lampView = reg.view<const Transform, game::PropLight>();
    for (auto e : lampView) {
        const Transform& tr = lampView.get<const Transform>(e);
        game::PropLight& pl = lampView.get<game::PropLight>(e);
        if (tr.layer != layer || !reg.all_of<game::StaticPropTag>(e)) {
            pl.slot = game::kNoLightSlot;
            continue;
        }
        // Проп помнит свой слот сам — он и есть стабильная идентичность.
        pl.slot = put_lamp(pl.slot, game::lamp_point(reg, e, tr.pos, pl),
                           pl.radiusM, pl.color, 0.0f);
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> byId =
        std::move(g_bakedSlotById);
    std::sort(byId.begin(), byId.end());
    g_bakedSlotById.clear();
    for (const game::BakedLight& bl : g_bakedFloorLights) {
        std::uint32_t slot = game::kNoLightSlot;
        const auto it = std::lower_bound(
            byId.begin(), byId.end(),
            std::pair<std::uint32_t, std::uint32_t>{bl.id, 0u});
        if (it != byId.end() && it->first == bl.id) slot = it->second;
        slot = put_lamp(slot, bl.pos, bl.radiusM, bl.color, bl.intensity);
        g_bakedLightSlots.push_back(slot);
        if (slot != game::kNoLightSlot) g_bakedSlotById.emplace_back(bl.id, slot);
    }
    std::uint32_t tombstoned = 0;
    for (std::size_t i = 0; i < g_lampTable.lamps.size(); ++i) {
        if (confirmed[i]) continue;
        if (g_lampTable.lamps[i].radiusM == 0.0f) continue;
        g_lampTable.lamps[i].radiusM = 0.0f;
        g_lampTable.base[i] = 0.0f;
        g_staticLightBase[i].posRadius.w = 0.0f;
        g_staticLightBase[i].colorIntensity.w = 0.0f;
        g_slotDeadGen[i] = g_staticTableGen; // переработается после полного бейка
        ++tombstoned;
    }
    if (tombstoned > 0)
        light_log("[slots] %u lamps died -> tombstones; table %zu slots\n",
                  tombstoned, g_lampTable.lamps.size());
    if (tombstoned > 0)
        std::fprintf(stderr,
                     "[light-grid] %u lamps died -> tombstones (slots stay, ids "
                     "of the rest do not move; recycled after the next full "
                     "light bake)\n",
                     tombstoned);
    if (budgetDropped > 0)
        std::fprintf(stderr,
                     "[light-grid] GIGA_LIGHT_BUDGET=%u: %u static lamps cut\n",
                     kBudget, budgetDropped);
    light_log("[slots] table rebuilt: %zu slots, %zu baked clusters, gen %u "
              "(recycle allowed below gen %u)\n",
              g_lampTable.lamps.size(), g_bakedLightSlots.size(),
              g_staticTableGen + 1, g_lightVisTableGen);
    ++g_staticTableGen;
    game::lamp_levels_step(reg, layer, g_lampTable, net, simTick);
}

// Кольцо wall-clock кадров для перф-свода --shot (пишется в топе кадра).
static const float* g_wallRing = nullptr;
static unsigned g_wallSeen = 0;
static float g_wallFirstMs = -1.0f;  // первый кадр (загрузка); в кольце его нет

struct CarveTiming {
    bool carved = false;
    std::size_t cells = 0;     // Σ dirtyCells за кадр
    float sphereMs = 0.0f;     // carve_sphere
    float lightMatMs = 0.0f;   // bake_material_lights + статик-таблица ламп
    float mirrorMarkMs = 0.0f; // voxelMirror.mark_dirty (только метки)
    float diffMs = 0.0f;       // mark_diffusion_dirty
    float patchMs = 0.0f;      // nav.patch_carved_cells
    float partMs = 0.0f;       // spawn_carve_particles
    float anchorMs = 0.0f;     // anchor_validate_step
    float antrMs = 0.0f;       // antourage_carve_step_here
    float siteMs = 0.0f;       // весь карв-сайт скобкой (site−Σ = немеряное)
    float propSkinMs = 0.0f;   // merge_ecs_prop_meshes в хвосте кадра
    float lgridMs = 0.0f;      // collect_scene_lights + update_and_dispatch
    float flushMs = 0.0f;      // voxelMirror.flush (CPU-сторона стейджинга)
};
static CarveTiming g_carveT;

// Кто и сколько пишет в мир — счёт единственной двери писателя геометрии
// (`geometry_changed`, ниже). Печатается на выходе строкой `[geom]`.
static game::GeomWriteStats g_geomStats;
static game::MaskChurn g_maskChurn;
static int g_maskChurnFloor = 0; // этаж, чей счёт сейчас копится

// Напечатать перепись этажа и начать новую. Этажи НЕ складываются: сумма по
// двум геометриям отвечала бы на вопрос, которого никто не задавал.
static void mask_churn_report(int floor) {
    if (g_maskChurn.records == 0) return;
    const game::MaskChurnSummary cs = game::mask_churn_summary(g_maskChurn);
    std::fprintf(stderr,
                 "[sreda] этаж %d, маски от автомата: клетко-записей %llu, "
                 "разных клеток %u, колонн %u (сквозных, от %d слоёв: %u), "
                 "слоёв вдоль низа занято %u из %d | поток: первая половина "
                 "окон %u, вторая %u | битов улеглось %llu / %llu, ушло %llu "
                 "/ %llu (те же половины)\n",
                 floor, static_cast<unsigned long long>(cs.records), cs.cells,
                 cs.columns, game::kChurnThroughDepths, cs.through,
                 cs.depthsUsed, kMacroDim, cs.flowFirst, cs.flowLast,
                 static_cast<unsigned long long>(cs.laidFirst),
                 static_cast<unsigned long long>(cs.laidLast),
                 static_cast<unsigned long long>(cs.goneFirst),
                 static_cast<unsigned long long>(cs.goneLast));
    g_maskChurn = game::MaskChurn{};
}

static game::DeathCauses g_deathCauses;
static std::uint32_t g_deathCausesPrinted = 0;

// Сторож края — счёт единственного писателя скорости и заявителей, печать
// `[kray]`. Копится за весь прогон, как счёт причин смерти.
static std::uint64_t g_edgeHeld = 0;
static std::uint64_t g_edgeLegs = 0;
static std::uint64_t g_edgePrinted = 0;

static std::uint64_t g_pelengClaims[game::kSteerRankCount] = {};
static std::uint64_t g_pelengDir[game::kSteerRankCount] = {};
static std::uint64_t g_pelengStalled[game::kSteerRankCount] = {};

struct RegrowAtom {
    std::uint32_t key;
    CellType was;
};
static int g_regrowWatch = 0; // 0 выкл / 1 редкий скан / 2 поточечный
static std::vector<RegrowAtom> g_regrowRing;
static std::size_t g_regrowHead = 0;
static std::uint32_t g_regrowVerifies = 0;

static void regrow_check(World& w, gpu::VoxelMirror& mirror,
                         const char* where, std::uint64_t tick) {
    if (g_regrowRing.empty()) return;
    const SubField<CellType>* rf =
        w.subfields().find<CellType>(kSubMaterialName);
    for (auto& ca : g_regrowRing) {
        if (ca.key == 0 && ca.was == 0) continue;
        const std::size_t ci = ca.key >> 9;
        const int bit = static_cast<int>(ca.key & 511u);
        const CellType* pg = rf ? rf->page(ci) : nullptr;
        CellType m = kCellAir;
        if (pg) m = pg[bit];
        else {
            const CellType base = w.grid().types()[ci];
            const SubMask& mk = w.grid().masks()[ci];
            if (mk.test(bit)) m = base;
            else if (mk.empty() && material_is_medium(base)) m = base;
        }
        if (m == kCellAir || material_is_medium(m)) continue;
        std::fprintf(stderr,
                     "[regrow] tick %llu ТОЧКА <%s> cell %zu bit %d: был %s, "
                     "стал %s — ВОСКРЕС В CPU-КАНОНЕ\n",
                     static_cast<unsigned long long>(tick), where, ci, bit,
                     kMatNames[static_cast<int>(ca.was)],
                     kMatNames[static_cast<int>(m)]);
        if (g_regrowVerifies < 3) {
            ++g_regrowVerifies;
            const bool ok = mirror.verify(w);
            std::fprintf(stderr, "[regrow] mirror verify: %s\n",
                         ok ? "CPU==GPU" : "DIVERGED");
        }
        ca.key = 0;
        ca.was = 0;
    }
}
static float g_mediumApplyMs = 0.0f;
static float g_mediumRecMs = 0.0f;
static float carve_ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(
               std::chrono::steady_clock::now() - t0)
        .count();
}

enum ProfSlot : unsigned {
    // внутри сим-тика (сумма по подшагам кадра)
    kProfTick,        // весь while(simAccum) — «прочее тика» = tick − сумма имён
    kProfNoise,       // noise_step — старение поля шума
    kProfDiffusion,   // ai_panic_publish_step + diffusion_tick
    kProfAi,          // ai_step + ai_equip_step
    kProfController,  // controller_step
    kProfPatrol,      // ai_patrol_step — наряд
    kProfServe,       // serve_step — деяния нужд и контроль окон тела
    kProfPlace,
    kProfWander,      // wander_step — прогулка
    kProfGuide,       // guide_step — ОДИН проход ведения (единственный писатель)
    kProfDoors,       // door_crowd_step — житель открывает дверь
    kProfAcoustics,
    kProfCombat,      // player_melee..mob_attack..hazard..projectile..charge
    kProfPhysics,
    kProfRigid,       // rigid_body_step (твердотелы/рагдоллы)
    kProfImpact,      // attachment_reaper_step + impact_damage_step
    kProfNeeds,       // encumbrance_step + needs_step
    // раз в кадр
    kProfFocus,       // focus_pick — прицел интеракций
    kProfWitness,
    kProfNav,         // nav.step — амортизированный ребейк
    // Этот и big_debt мерятся внутри while(simAccum): `tick` их уже включает, к кадру не прибавлять
    kProfBigJudge,    // ТОЛЬКО big_judge_step — порция флуда/конверсии
    kProfBigDebt,
    kProfCount
};
struct ProfRow {
    ProfSlot slot;
    const char* name;
};
static constexpr ProfRow kProfRows[] = {
    {kProfTick, "tick"},           {kProfNoise, "noise"},
    {kProfDiffusion, "diffusion"}, {kProfAi, "ai"},
    {kProfController, "controller"},
    {kProfPatrol, "patrol"},       {kProfServe, "serve"},
    {kProfPlace, "place"},
    {kProfWander, "wander"},       {kProfGuide, "guide"},
    {kProfDoors, "doors"},
    {kProfAcoustics, "acoustics"}, {kProfCombat, "combat"},
    {kProfPhysics, "physics"},     {kProfRigid, "rigid"},
    {kProfImpact, "impact"},       {kProfNeeds, "needs"},
    {kProfFocus, "focus"},         {kProfWitness, "witness"},
    {kProfNav, "nav"},             {kProfBigJudge, "big_judge"},
    {kProfBigDebt, "big_debt"}};
GIGA_TABLE_BY_ENUM(kProfRows, &ProfRow::slot, kProfCount);
static const char* prof_name(unsigned s) { return kProfRows[s].name; }
static bool g_profOn = [] {
    const char* e = std::getenv("GIGA_PROF");
    return e != nullptr && e[0] != '\0' && e[0] != '0';
}();
static float g_profFrameMs[kProfCount] = {};
static giga::prof::Ring g_profRing[kProfCount];
static unsigned g_profSpans = 0;
// База монотонных счётчиков суда на начало кадра ([world/destruct.h]).
static giga::BigJudgeCounters g_bjBase;
// Накопительный счёт тел, разбуженных долгом писателя АВТОМАТА (шов
// mediumMaskChanged → rigid_wake_dirty_cells) — печатается в rigid-stats.
static std::uint64_t g_profMediumRigidWakes = 0;
static std::chrono::steady_clock::time_point prof_now() {
    return g_profOn ? std::chrono::steady_clock::now()
                    : std::chrono::steady_clock::time_point{};
}
static void prof_add(unsigned slot, std::chrono::steady_clock::time_point t0) {
    if (g_profOn) g_profFrameMs[slot] += carve_ms_since(t0);
}

struct FrameMark {
    float carveMs = 0.0f;     // [carve] total этого кадра
    float lightSwapMs = 0.0f; // залив свапа бейка видимости на GPU
    float propSkinMs = 0.0f;  // merge_ecs_prop_meshes
    bool floorEntry = false;  // begin_floor_nav: Fresh-бейк (свет+rooms) синхронно
    float simMs = 0.0f;
    float renderMs = 0.0f;
};
static FrameMark g_frameMark;
// Верх кадра — точка отсчёта секций; ставится в блоке детектора хитча.
static std::chrono::steady_clock::time_point g_frameT0;

static void mark_diffusion_dirty(DiffusionDriver& driver, const MacroGrid& grid,
                                 LayerId layer,
                                 const std::vector<std::uint32_t>& dirtyCells) {
    if (driver.layer != layer) return;
    for (std::uint32_t idx : dirtyCells) {
        const int x = static_cast<int>(idx % kMacroDim);
        const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
        const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
        diffusion_mark_cell(grid, driver.scratch, x, y, z);
    }
}

static void collect_scene_lights(gpu::GpuLightGrid& grid, const vec3& camPos,
                                 float timeSec,
                                 const Registry& reg, LayerId activeLayer) {
    // Перестроенная статик-таблица (вход этажа, карв светоматериала) — залить
    // один раз; кадр дальше пишет только интенсивности и динамический хвост.
    if (g_lightTableUploadedGen != g_staticTableGen) {
        grid.set_static_table(g_staticLightBase.data(),
                              static_cast<std::uint32_t>(g_staticLightBase.size()));
        g_lightTableUploadedGen = g_staticTableGen;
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
    auto light_reaches_view = [&](const vec3& pos, float radius) {
        ++lrvTested;
        const float dx = wrap_delta_f(camPos.x, pos.x, kWorldExtent);
        const float dy = wrap_delta_f(camPos.y, pos.y, kWorldExtent);
        const float dz = wrap_delta_f(camPos.z, pos.z, kWorldExtent);
        const float reach = kFogRadius + radius;
        const bool in = dx * dx + dy * dy + dz * dz <= reach * reach;
        if (in) ++lrvPassed;
        return in;
    };

    for (auto e : reg.view<const game::Projectile, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != activeLayer) continue;
        const game::Projectile& proj = reg.get<const game::Projectile>(e);
        if (proj.ttlMs == 0 || !game::light_valid(proj.light)) continue;
        const game::LightDef& ld = game::light_def(proj.light);
        const float radiusM = static_cast<float>(ld.radiusMm) * 0.001f;
        if (light_reaches_view(tr.pos, radiusM))
            grid.add_light(tr.pos, radiusM, game::light_color(ld),
                           static_cast<float>(ld.intensityE3) * 0.001f *
                               game::flicker_factor(
                                   static_cast<game::FlickerProfile>(ld.flicker),
                                   tr.pos, timeSec));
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
            const float flicker = game::flicker_factor(
                static_cast<game::FlickerProfile>(pl.flicker), pos, timeSec);

            if (reg.all_of<game::StaticPropTag>(e)) {
                if (pl.slot < g_lampTable.level.size())
                    grid.set_static_intensity(pl.slot, g_lampTable.level[pl.slot] * flicker);
            } else {
                if (!light_reaches_view(pos, pl.radiusM)) {
                    ++dbgCulled;
                    continue;
                }
                grid.add_light(pos, pl.radiusM, pl.color, pl.intensity * flicker);
            }
            ++dbgLit;
        }
    }

    for (const std::uint32_t s : g_bakedLightSlots)
        if (s < g_lampTable.level.size()) grid.set_static_intensity(s, g_lampTable.level[s]);

    if (game::kMatMobileEmitterAny) {
        static std::vector<game::BakedLight> mobileLights;
        game::collect_mobile_emitter_lights(g_mobileEmitterField, camPos,
                                            kFogRadius, mobileLights);
        for (const game::BakedLight& ml : mobileLights) {
            if (!light_reaches_view(ml.pos, ml.radiusM)) continue;
            grid.add_light(ml.pos, ml.radiusM, ml.color, ml.intensity);
        }
    }

    for (const game::HandLamp& h : g_lampTable.hands) {
        if (!light_reaches_view(h.pos, h.radiusM)) continue;
        const float intensity =
            h.level * game::flicker_factor(static_cast<game::FlickerProfile>(h.flicker),
                                           h.pos, timeSec);
        if (h.cosOuter > -1.5f)
            grid.add_light(h.pos, h.radiusM, h.color, intensity, h.dir, h.cosOuter);
        else
            grid.add_light(h.pos, h.radiusM, h.color, intensity);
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



const game::FloorCatalog& floor_catalog() {
    static game::FloorCatalog cat;
    static const bool ok = [] {
        const bool good = game::build_default_floor_catalog(cat);
        if (!good)
            std::fprintf(stderr,
                         "[floors] catalog claim REFUSED: %d conflicts, first at "
                         "floor %d — two modules on one number\n",
                         cat.conflicts(), cat.first_conflict());
        return good;
    }();
    (void)ok;
    return cat;
}

float samosbor_fog_scale(const game::SamosborState& st) {
    const float p = game::samosbor_phase01(st);
    if (st.phase == static_cast<std::uint8_t>(game::SamosborPhase::Active)) {
        const float in_ = p < 0.2f ? p / 0.2f : 1.0f;
        return 1.0f - (1.0f - kSamosborFogSqueeze) * in_;
    }
    if (st.phase == static_cast<std::uint8_t>(game::SamosborPhase::Aftermath))
        return kSamosborFogSqueeze + (1.0f - kSamosborFogSqueeze) * p;
    return 1.0f;
}

const game::FloorSpec* spec_for_floor(int number) {
    const game::FloorDef* def = floor_catalog().claimed(number);
    return def ? &game::floor_spec(def->kind) : nullptr;
}
game::FloorKind kind_for_floor(int number) {
    const game::FloorDef* def = floor_catalog().claimed(number);
    if (!def) {
        std::fprintf(stderr,
                     "[floors] FATAL: этаж %d не заявлен ни одним модулем — "
                     "вид спрошен у несуществующего этажа\n",
                     number);
        std::abort();
    }
    return def->kind;
}

constexpr std::uint32_t kMobSpawnCap = 600;

constexpr int kMaxSaveSlots = 8;
int g_saveSlot = 1;

void slot_dir_path(char* out, std::size_t cap, int slot) {
    const std::string p = giga::app::app_paths().slot_dir(slot);
    std::snprintf(out, cap, "%s", p.c_str());
}
void run_save_path(char* out, std::size_t cap) {
    const std::string p = giga::app::app_paths().run_save(g_saveSlot);
    std::snprintf(out, cap, "%s", p.c_str());
}
using giga::app::read_bytes_file;
using giga::app::slot_occupied;
using giga::app::write_bytes_file;

game::ItemInstances g_itemInstances;
game::Desires g_desires;

void npc_title(const game::NpcPool& pool, game::NpcId id, char* out, std::size_t cap) {
    const char* fac = game::faction_name(
        static_cast<game::Faction>(pool.faction(id) % game::kFactionCount));
    const char* first = pool.name(id).data();
    const char* last = pool.surname(id).data();
    const bool hasFirst = first && first[0] != '\0';
    const bool hasLast = last && last[0] != '\0';
    if (hasFirst && hasLast)
        std::snprintf(out, cap, "%s %s · %s", first, last, fac);
    else if (hasFirst || hasLast)
        std::snprintf(out, cap, "%s · %s", hasFirst ? first : last, fac);
    else
        std::snprintf(out, cap, "%s", fac);
}

bool commit_run(const game::SaveState& st) {
    std::vector<std::uint8_t> bytes;
    game::save_write(st, bytes);
    return giga::app::slot_commit(g_saveSlot, bytes);
}

void flush_floor_write(); // 5a, определён ниже — синхронный писатель ждёт хвост

bool write_floor_file(const World& w, int floor,
                      const game::FloorEntityState& ents,
                      const game::FloorModuleKey& key) {
    const auto t0 = std::chrono::steady_clock::now();
    flush_floor_write();
    const auto t1 = std::chrono::steady_clock::now();
    std::vector<std::uint8_t> bytes;
    game::floor_file_write(w, floor, bytes, &ents, &key);
    const auto t2 = std::chrono::steady_clock::now();
    const std::string path = giga::app::slot_floor_write(g_saveSlot, floor);
    const bool ok = !path.empty() && write_bytes_file(bytes, path.c_str());
    const auto t3 = std::chrono::steady_clock::now();
    const auto ms = [](std::chrono::steady_clock::time_point a,
                       std::chrono::steady_clock::time_point b) {
        return std::chrono::duration<float, std::milli>(b - a).count();
    };
    std::fprintf(stderr,
                 "[save] floor %d sync write: flush-wait %.0f | encode %.0f | "
                 "disk %.0f ms (%.1f МиБ)\n",
                 floor, ms(t0, t1), ms(t1, t2), ms(t2, t3),
                 static_cast<double>(bytes.size()) / (1024.0 * 1024.0));
    return ok;
}

std::future<bool> g_floorWritePending;
void flush_floor_write() {
    if (g_floorWritePending.valid()) {
        const bool ok = g_floorWritePending.get();
        if (!ok)
            std::fprintf(stderr, "[save] BACKGROUND floor write FAILED\n");
    }
}
void write_floor_file_async(World& w, int floor,
                            game::FloorEntityState ents,
                            game::FloorModuleKey key) {
    flush_floor_write();
    std::string p = giga::app::slot_floor_write(g_saveSlot, floor);
    if (p.empty()) {
        std::fprintf(stderr, "[save] ОШИБКА: этаж %d не записан — черновик слота занят "
                             "недописанным снимком\n", floor);
        return;
    }
    // Страницы уводятся перемещением, не копией: после вызова их у World нет; копия пула — хитч
    const auto t0 = std::chrono::steady_clock::now();
    auto types = std::make_shared<std::vector<CellType>>(w.grid().types());
    auto masks = std::make_shared<std::vector<SubMask>>(w.grid().masks());
    std::shared_ptr<SubField<CellType>> mats;
    if (SubField<CellType>* f = w.subfields().find<CellType>(kSubMaterialName))
        mats = std::make_shared<SubField<CellType>>(std::move(*f));
    std::shared_ptr<SubField<StainRGB>> stains;
    if (SubField<StainRGB>* sf = w.subfields().find<StainRGB>(kStainFieldName))
        stains = std::make_shared<SubField<StainRGB>>(std::move(*sf));
    auto ep = std::make_shared<game::FloorEntityState>(std::move(ents));
    std::fprintf(stderr, "[lift] leave %d: copy %.0f ms, encode+disk in background\n",
                 floor,
                 std::chrono::duration<float, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count());
    g_floorWritePending =
        std::async(std::launch::async,
                   [types, masks, mats, stains, ep, key, floor, p]() {
            World tmp;
            tmp.grid().types_mut() = std::move(*types);
            tmp.grid().masks_mut() = std::move(*masks);
            if (mats)
                tmp.subfields().get_or_create<CellType>(kSubMaterialName) =
                    std::move(*mats);
            if (stains)
                tmp.subfields().get_or_create<StainRGB>(kStainFieldName) =
                    std::move(*stains);
            const std::size_t settled = settle_uniform_pages(tmp);
            if (settled > 0)
                std::fprintf(stderr,
                             "[floor] %d: exit settle %zu uniform pages "
                             "folded before codec\n",
                             floor, settled);
            std::vector<std::uint8_t> bytes;
            game::floor_file_write(tmp, floor, bytes, ep.get(), &key);
            return write_bytes_file(bytes, p.c_str());
        });
}

std::future<void> g_lightVisStorePending;
void light_vis_cache_path(std::uint64_t key, char* out, std::size_t cap) {
    const std::string p = giga::app::app_paths().light_vis_file(key);
    std::snprintf(out, cap, "%s", p.c_str());
}
void flush_light_vis_store() {
    if (g_lightVisStorePending.valid()) g_lightVisStorePending.get();
}
void prune_light_vis_cache(std::size_t keep) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    const fs::path cacheDir =
        giga::app::fs_path_from_utf8(giga::app::app_paths().light_vis_dir());
    fs::directory_iterator it(cacheDir, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".lvc") continue;
        std::error_code tec;
        files.emplace_back(fs::last_write_time(it->path(), tec), it->path());
    }
    if (files.size() <= keep) return;
    std::sort(files.begin(), files.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 0; i + keep < files.size(); ++i)
        fs::remove(files[i].second, ec);
}

std::mutex g_restoreMx;
std::unordered_map<int, game::FloorEntityState> g_pendingRestore;

bool take_pending_restore(int floor, game::FloorEntityState& out) {
    std::lock_guard<std::mutex> lk(g_restoreMx);
    auto it = g_pendingRestore.find(floor);
    if (it == g_pendingRestore.end()) return false;
    out = std::move(it->second);
    g_pendingRestore.erase(it);
    return true;
}

bool apply_floor_file(World& w, int floor, const game::FloorModuleKey& key) {
    {
        std::lock_guard<std::mutex> lk(g_restoreMx);
        g_pendingRestore.erase(floor);
    }
    const std::string path = giga::app::slot_floor_read(g_saveSlot, floor);
    std::vector<std::uint8_t> bytes;
    if (!read_bytes_file(bytes, path.c_str())) return false;
    game::SaveError err = game::SaveError::None;
    game::FloorEntityState ents;
    if (!game::floor_file_read(bytes.data(), bytes.size(), w, nullptr, &err,
                               &key, &ents)) {
        std::fprintf(stderr, "[save] %s refused: %s (floor regenerates pristine)\n",
                     path.c_str(), game::save_error_text(err));
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(g_restoreMx);
        g_pendingRestore[floor] = std::move(ents);
    }
    return true;
}

bool read_run(game::SaveState& st, const char* path, game::SaveError& err) {
    err = game::SaveError::None;
    std::vector<std::uint8_t> bytes;
    if (!read_bytes_file(bytes, path)) return false;
    return game::save_read(bytes.data(), bytes.size(), st, &err);
}

std::uint32_t refresh_floor_containers(Registry& reg, const World& world,
                                      int floorNumber, LayerId layer) {
    // Clear whatever the previous occupant of this layer slot left behind.
    std::vector<Entity> old_;
    for (auto e : reg.view<const game::Container, const Transform>())
        if (reg.get<const Transform>(e).layer == layer) old_.push_back(e);
    for (Entity e : old_) reg.destroy(e);

    return game::spawn_floor_containers(
        reg, world, floorNumber, game::floor_spec(kind_for_floor(floorNumber)), layer,
        /*seed=*/0xC0FFEEu ^ static_cast<std::uint32_t>(floorNumber) * 0x9e3779b9u,
        /*cap=*/64, &g_itemInstances);
}

std::uint32_t refresh_floor_mobs(Registry& reg, const World& world, int floorNumber,
                                 LayerId layer, std::uint64_t tick) {
    game::despawn_layer_mobs(reg, layer);
    const game::FloorKind kind = kind_for_floor(floorNumber);
    const game::FloorSpec& spec = game::floor_spec(kind);
    std::uint32_t count = game::spawn_floor_mobs(
        reg, world, floorNumber, game::danger_for_hostility(spec.hostility),
        layer,
        /*seed=*/0xB0B5EEDu ^ static_cast<std::uint32_t>(floorNumber) * 0x9e3779b9u,
        tick, kMobSpawnCap);

    {
        std::uint32_t heads = 0, standing = 0, inSolid = 0, inAir = 0;
        for (auto e : reg.view<const game::MobRef, const Transform, const AABB>()) {
            const Transform& tr = reg.get<const Transform>(e);
            if (tr.layer != layer) continue;
            ++heads;
            const StandProbe p =
                stand_probe(world, tr.pos, reg.get<const AABB>(e).half);
            if (!p.fits) ++inSolid;
            else if (!p.supported) ++inAir;
            else ++standing;
        }
        std::fprintf(stderr,
                     "[mobs] этаж %d: голов %u, стоят %u, в тверди %u, в "
                     "воздухе %u\n",
                     floorNumber, heads, standing, inSolid, inAir);
    }
    return count;
}

std::uint32_t seed_floor_props(Registry& reg, const World& world,
                               int floorNumber, LayerId layer,
                               unsigned padicSeed,
                               const game::FloorRooms& rooms,
                               std::uint64_t tick,
                               game::NetworkTopology* network = nullptr) {
    const std::uint32_t wallSeed =
        1337u ^ (static_cast<std::uint32_t>(floorNumber) * 0x9e3779b9u);
    const game::FloorSpec* spec = spec_for_floor(floorNumber);
    std::uint32_t count = game::seed_wall_interactables(
        reg, world, layer, wallSeed, spec->wallDevices,
        game::kMaxDeviceBands);
    std::fprintf(stderr, "[props] wall devices seeded: %u\n", count);
    // Напольные станции крафта — та же строка этажа (floorDevices): станок
    // достижим прицелом, 167 рецептов живут в мире, не только в таблицах.
    const std::uint32_t nStations = game::seed_floor_standing_devices(
        reg, world, layer, wallSeed, spec->floorDevices,
        game::kMaxDeviceBands);
    count += nStations;
    std::fprintf(stderr, "[props] floor stations seeded: %u\n", nStations);

    const std::uint32_t nLamps = game::seed_ceiling_lights(
        reg, world, layer, wallSeed, spec->ceilingLights,
        game::kMaxDeviceBands);
    count += nLamps;
    std::fprintf(stderr, "[props] ceiling lamps seeded: %u\n", nLamps);
    count += game::floor_place_content(game::FloorPlaceCtx{
        reg, world, rooms, *spec, layer, floorNumber, padicSeed, tick, network});
    return count;
}

void floor_light_rebuild(Registry& reg, const World& world, int floorNumber,
                         LayerId layer) {
    game::rebuild_emitter_field(world, g_emitterField);
    game::rebuild_mobile_emitter_field(world, g_mobileEmitterField);
    g_emitterClusters = {};
    g_bakedFloorLights =
        game::bake_material_lights(world, g_emitterField, g_emitterClusters);
    if (!g_bakedFloorLights.empty())
        std::fprintf(stderr, "[light-bake] floor %d: %zu emitter clusters\n",
                     floorNumber, g_bakedFloorLights.size());

    rebuild_static_light_table(reg, layer, /*reset=*/true);

    // Перепись навесов света: число и отпечаток каждым прибытием — правка
    // источника чисел света обязана оставить отпечаток бит-в-бит.
    const game::LightCensus lc = game::light_census(reg, layer);
    std::fprintf(stderr,
                 "[свет] этаж %d: навесов света %u (сеть %u), светятся слотом %u (до %u), отпечаток %016llx\n",
                 floorNumber, lc.lights, lc.mains, lc.glowing, lc.maxSlot,
                 static_cast<unsigned long long>(lc.print));
}



static void report_floor_places(const Registry& reg,
                                const game::FloorRooms& rooms, LayerId layer,
                                int floorNumber) {
    const game::InteractorCensus ic = game::interactor_census(reg, layer);
    std::uint32_t supplied = 0;
    const std::uint64_t sp = game::rooms_supply_print(rooms, supplied);
    std::fprintf(stderr,
                 "[место] этаж %d: интеракторов на пропах %u (деяние %u), "
                 "отпечаток %016llx; [запас] комнат с предложением %u, "
                 "отпечаток %016llx\n",
                 floorNumber, ic.hangs, ic.serve,
                 static_cast<unsigned long long>(ic.print), supplied,
                 static_cast<unsigned long long>(sp));
}

static void upload_wires(gpu::VerletPass& verletPass,
                         const game::AntourageBake* ab) {
    if (!verletPass.ready()) return;
    static std::vector<gpu::GpuWireChain> packed;
    packed.clear();
    if (ab != nullptr) {
        for (const game::WireChain& c : ab->wires) {
            gpu::GpuWireChain g{};
            g.meta = vec4{c.restLen, 1.0f, 0.0f, static_cast<float>(c.matId)};
            for (int i = 0; i < gpu::kWireChainPoints; ++i) {
                const bool pinned = (c.pinMask >> i) & 1u;
                g.cur[i] = vec4{c.p[i].x, c.p[i].y, c.p[i].z,
                                pinned ? 0.0f : 1.0f};
                g.prev[i] = vec4{c.p[i].x, c.p[i].y, c.p[i].z, 0.0f};
            }
            packed.push_back(g);
        }
    }
    verletPass.upload_wires(packed.data(),
                            static_cast<std::uint32_t>(packed.size()));
    if (std::getenv("GIGA_WIRE_DBG") != nullptr)
        for (std::size_t i = 0; i < packed.size() && i < 20; ++i)
            std::fprintf(stderr, "[wire] %zu mid (%.1f %.1f %.1f)\n", i,
                         packed[i].cur[4].x, packed[i].cur[4].y,
                         packed[i].cur[4].z);
}

// Pack the game-side cloth sheets into the render pass's POD format — the
// third primitive's twin of upload_wires (render never includes game/).
static void upload_cloths(gpu::VerletPass& verletPass,
                          const game::AntourageBake* ab) {
    if (!verletPass.ready()) return;
    static std::vector<gpu::GpuClothSheet> packed;
    packed.clear();
    static_assert(gpu::kClothGridPoints == game::kClothPoints,
                  "grid shape is the CPU/GPU lockstep");
    if (ab != nullptr) {
        for (const game::ClothSheet& s : ab->cloths) {
            gpu::GpuClothSheet g{};
            g.meta = vec4{s.restX, 1.0f, s.restY,
                          static_cast<float>(s.matId)};
            for (int i = 0; i < gpu::kClothGridPoints; ++i) {
                const bool pinned = (s.pinMask >> i) & 1u;
                g.cur[i] = vec4{s.p[i].x, s.p[i].y, s.p[i].z,
                                pinned ? 0.0f : 1.0f};
                g.prev[i] = vec4{s.p[i].x, s.p[i].y, s.p[i].z, 0.0f};
            }
            packed.push_back(g);
        }
    }
    verletPass.upload_cloths(packed.data(),
                             static_cast<std::uint32_t>(packed.size()));
    if (std::getenv("GIGA_WIRE_DBG") != nullptr)
        for (std::size_t i = 0; i < packed.size() && i < 20; ++i)
            std::fprintf(stderr, "[cloth] %zu top (%.1f %.1f %.1f)\n", i,
                         packed[i].cur[3].x, packed[i].cur[3].y,
                         packed[i].cur[3].z);
}

namespace {

struct ParticleRng {
    std::uint32_t s;
    // [-1, 1)
    float next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return static_cast<float>(static_cast<std::int32_t>(s)) *
               (1.0f / 2147483648.0f);
    }
};

void pack_particles(std::vector<gpu::GpuParticle>& out, const vec3& pos,
                    const vec3& dir, const game::ParticleDef& def,
                    const vec3& tint, std::uint8_t count, std::uint32_t seed) {
    ParticleRng rng{seed * 0x9e3779b9u + 1u};
    for (std::uint8_t k = 0; k < count; ++k) {
        gpu::GpuParticle p{};
        const float life = def.lifeS * (0.7f + 0.3f * (rng.next() * 0.5f + 0.5f));
        p.posLife = vec4{pos.x + rng.next() * 0.12f, pos.y + rng.next() * 0.12f,
                         pos.z + rng.next() * 0.12f, life};
        p.velTotal = vec4{(dir.x + rng.next() * 0.6f) * def.speedMps,
                          (dir.y + rng.next() * 0.6f) * def.speedMps,
                          (dir.z + rng.next() * 0.6f) * def.speedMps, life};
        p.colorSize = vec4{tint.x, tint.y, tint.z, def.sizeM};
        p.phys = vec4{def.gravityMul, def.drag, def.bounce,
                      static_cast<float>(def.emissive)};
        out.push_back(p);
    }
}

void drain_particle_bursts(gpu::VerletPass& pass,
                           game::ParticleBurstQueue& q) {
    if (!pass.ready() || q.count == 0) {
        q.clear();
        return;
    }
    static std::vector<gpu::GpuParticle> tmp;
    tmp.clear();
    for (std::uint16_t i = 0; i < q.count; ++i) {
        const game::ParticleBurst& b = q.items[i];
        const game::ParticleDef& def = game::kParticleTable[b.kind];
        const vec3 tint = def.colorFromMaterial
                              ? kMaterial[b.matId < kMatCount ? b.matId : 0]
                              : vec3{def.r, def.g, def.b};
        if (b.kind == static_cast<std::uint8_t>(game::particle_row("shard"))) {
            // Черепки — свой банк пула: спавн-POD тот же, разворот в пары
            // делает пасс (ось/кувырок из сида — bit-identical).
            static std::vector<gpu::GpuParticle> shardTmp;
            shardTmp.clear();
            pack_particles(shardTmp, b.pos, b.dir, def, tint, b.count,
                           b.seed);
            pass.spawn_shards(shardTmp.data(),
                              static_cast<std::uint32_t>(shardTmp.size()),
                              b.seed);
            continue;
        }
        pack_particles(tmp, b.pos, b.dir, def, tint, b.count, b.seed);
    }
    pass.spawn_particles(tmp.data(), static_cast<std::uint32_t>(tmp.size()));
    q.clear();
}

void spawn_carve_particles(gpu::VerletPass& pass, const CarveResult& res,
                           std::uint32_t seed) {
    if (!pass.ready()) return;
    static std::vector<gpu::GpuParticle> tmp;
    tmp.clear();
    const auto voxel_pos = [](const CarvedVoxel& v) {
        const int cx = static_cast<int>(v.cell) & 127;
        const int cy = (static_cast<int>(v.cell) >> 7) & 127;
        const int cz = (static_cast<int>(v.cell) >> 14) & 127;
        const int sx = v.bit & 7, sy = (v.bit >> 3) & 7, sz = v.bit >> 6;
        return vec3{(static_cast<float>(cx * 8 + sx) + 0.5f) * kVoxelSize,
                    (static_cast<float>(cy * 8 + sy) + 0.5f) * kVoxelSize,
                    (static_cast<float>(cz * 8 + sz) + 0.5f) * kVoxelSize};
    };
    const game::ParticleDef& dust =
        game::particle_def(game::particle_row("dust"));
    const std::size_t nd = res.destroyed.size();
    const std::size_t sd = nd > 48 ? nd / 48 : 1;
    for (std::size_t i = 0; i < nd; i += sd) {
        const CarvedVoxel& v = res.destroyed[i];
        const vec3 tint = kMaterial[v.mat < kMatCount ? v.mat : 0];
        pack_particles(tmp, voxel_pos(v), vec3{0.0f, 0.0f, 0.35f}, dust, tint,
                       1, seed ^ static_cast<std::uint32_t>(i));
    }
    const game::ParticleDef& debris =
        game::particle_def(game::particle_row("debris"));
    const std::size_t nt = res.detached.size();
    const std::size_t st = nt > 24 ? nt / 24 : 1;
    for (std::size_t i = 0; i < nt; i += st) {
        const CarvedVoxel& v = res.detached[i];
        const vec3 tint = kMaterial[v.mat < kMatCount ? v.mat : 0];
        pack_particles(tmp, voxel_pos(v), vec3{0.0f, 0.0f, -0.2f}, debris,
                       tint, 1, seed ^ 0x5bd1e995u ^
                                    static_cast<std::uint32_t>(i));
    }
    pass.spawn_particles(tmp.data(), static_cast<std::uint32_t>(tmp.size()));
}

} // namespace

static std::vector<std::pair<std::uint16_t, gpu::PropInstance>>
    g_propMergeCache;

static void emit_prop_instances(
    gpu::PropPass& propPass,
    const std::vector<game::DetachedPiece>* falling) {
    propPass.clear_instances();
    for (const auto& [mesh, pi] : g_propMergeCache)
        propPass.add_mesh_instance(mesh, pi);
    if (falling != nullptr) {
        for (const game::DetachedPiece& d : *falling) {
            gpu::PropInstance pi{};
            pi.origin = d.pos;
            pi.rot = quat_about_z(d.yaw);
            pi.scale = d.scale;
            pi.matId = d.matId;
            pi.color = kMaterial[d.matId < kMatCount ? d.matId : 0];
            if (d.shape < static_cast<std::uint8_t>(gpu::kPropShapeCount))
                propPass.add_instance(static_cast<gpu::PropShape>(d.shape),
                                      pi);
        }
    }
}

static void merge_ecs_prop_meshes(const Registry& reg, LayerId layer,
                                  gpu::PropPass& propPass,
                                  const game::AntourageBake* ab,
                                  const World& world,
                                  std::vector<vec3>* dripEmitters = nullptr,
                                  const std::vector<game::DetachedPiece>* falling =
                                      nullptr) {
    g_propMergeCache.clear();
    auto cache_instance = [](std::uint16_t mesh, const gpu::PropInstance& pi) {
        g_propMergeCache.emplace_back(mesh, pi);
    };
    static std::vector<game::PropMeshInstance> insts;
    insts.clear();
    game::collect_static_prop_mesh_instances(reg, layer, insts);
    auto view = reg.view<const Transform, const game::PropMesh, const game::StaticPropTag>();
    std::size_t idx = 0;
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (idx >= insts.size()) break;
        const auto& m = insts[idx++];
        std::uint16_t meshIdx = m.shape;
        std::uint32_t lookLayer = 0u;
        if (const auto* po = reg.try_get<const game::PropOf>(e);
            po != nullptr && game::prop_valid(po->id)) {
            const game::PropDef& pd = game::prop_def(po->id);
            if (pd.model < game::kPropModelCount) {
                meshIdx = game::prop_mesh(pd);
                lookLayer = game::prop_layer(pd);
            }
        }
        if (meshIdx >= kMeshCount) continue;
        gpu::PropInstance pi{};
        pi.origin    = m.origin;
        pi.rot       = m.rot;
        pi.color     = m.color;
        pi.scale     = m.scale;
        pi.matId     = m.matId;
        pi.flags     = m.flags;
        pi.look      = lookLayer;
        pi.lightSlot = m.lightSlot < gpu::kNoGlowSlot
                           ? static_cast<std::uint16_t>(m.lightSlot)
                           : gpu::kNoGlowSlot;
        cache_instance(meshIdx, pi);
    }
    if (ab == nullptr) {
        emit_prop_instances(propPass, falling);
        return;
    }
    static const bool antourageDebug =
        std::getenv("GIGA_ANTOURAGE_DEBUG") != nullptr;
    if (dripEmitters) dripEmitters->clear();
    for (const game::AntourageInstance& it : ab->instances) {
        if (!game::antourage_alive(world, it)) {
            if (dripEmitters && it.matId == material_row("pipe_metal") &&
                dripEmitters->size() < 96)
                dripEmitters->push_back(it.pos);
            continue;
        }
        gpu::PropInstance pi{};
        pi.origin = it.pos;
        pi.rot = quat_about_z(it.yaw);
        pi.scale = it.scale;
        pi.matId = it.matId;
        const bool ownColor =
            it.color.x != 0.0f || it.color.y != 0.0f || it.color.z != 0.0f;
        pi.color = antourageDebug ? vec3{1.0f, 0.0f, 1.0f}
                   : ownColor     ? it.color
                                  : kMaterial[it.matId < kMatCount ? it.matId
                                                                   : 0];
        if (it.shape < static_cast<std::uint8_t>(gpu::kPropShapeCount))
            cache_instance(it.shape, pi);
    }

    emit_prop_instances(propPass, falling);
}

void begin_floor_nav(const World& world, int floorNumber,
                     game::RebakeScheduler& bake,
                     const game::FloorRooms* rooms = nullptr,
                     const game::Doors* doors = nullptr,
                     bool lightAsync = false,
                     const game::NetworkTopology* network = nullptr) {
    const game::FloorKind kind = kind_for_floor(floorNumber);
    g_frameMark.floorEntry = true;
    bake.set_light_table(g_lampTable.lamps.data(), g_lampTable.lamps.size(),
                         gpu::kGridCellSlots, g_staticTableGen);
    bake.start_fresh(
        world.grid(), kind, floorNumber, rooms, world.gravity().regime,
        lightAsync, doors,
        (network != nullptr && !network->empty()) ? network : nullptr);
    if (doors != nullptr) bake.sync_sound_doors(world, *doors);
    std::fprintf(stderr, "[nav] bake begins: nav holds %.1f MiB\n",
                 static_cast<double>(bake.resident_bytes()) / (1024.0 * 1024.0));
}

std::uint32_t finish_floor_nav(Registry& reg, LayerId layer,
                               const game::RebakeScheduler& bake) {
    std::uint32_t n = game::wander_init(reg, layer);
    std::uint32_t aiCount = game::ai_init(reg, layer);
    std::fprintf(stderr,
                 "[nav] bake zones %.0f ms | resident %.1f MiB | "
                 "%u residents given legs | %u AI brains attached "
                 "(async, off the main thread)\n",
                 bake.last_zones_ms(),
                 static_cast<double>(bake.resident_bytes()) / (1024.0 * 1024.0),
                 n, aiCount);
    return n;
}

static std::string resolve_shader_dir() {
    return giga::app::resolve_resource_dir(
        "GIGA_SHADER_DIR", "shaders", SDL_GetBasePath(),
        "prop.frag.spv", GIGA_SHADER_DIR);
}

} // namespace

int main(int argc, char** argv) {
    giga::app::cpuid_require_avx2();
    std::fprintf(stderr, "[build] gigahrush2 собран %s %s\n", __DATE__,
                 __TIME__);
// Без заявки недогруженный главный поток уезжает на энергоэффективные ядра, и тик дорожает
#ifdef __APPLE__
    const int qosRc =
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    std::fprintf(stderr,
                 "[thread] главный поток: класс планирования "
                 "user-interactive (%s)\n",
                 qosRc == 0 ? "принят" : "ОТКАЗ");
#endif
    const char* shotPath = nullptr;
    int shotFrames = 600;    // ~10 s at 60 Hz: long enough for the first nav bake
    int shotRide = 0;        // floors to descend before capturing
    int shotFloor = 0;
    bool shotFloorWanted = false;
    int shotFramesSeen = 0;
    int shotRideDone = 0;
    int shotLift = 0;
    bool shotLiftWanted = false;
    int shotLiftLeg = 0; // 0: туда, 1: домой, 2: готово
    int shotLiftHome = 0;
    gpu::Capture shotCap{};
    bool hasCustomPos = false;
    vec3 customPos{89.0f, 71.0f, 2.9f};
    bool hasCustomAng = false;
    float customYaw = 0.8f, customPitch = -0.5f;
    bool shotOrbit = false;
    std::string shotAction;
    bool shotActionConsumed = false; // one-shot save/load; attack stays held
    const char* execScript = nullptr;
    std::uint64_t execResumeTick = 0;
    bool shotLetopisPrinted = false; // --action letopis: ответ печатается раз
    bool shotNetDone = false;
    std::uint32_t shotNetWaitTicks = 0u;
    int exitCode = 0;
    Entity shotPerkiBody[2] = {entt::null, entt::null};
    std::uint8_t shotPerkiLevel[2] = {0, 0};
    std::uint64_t shotZhelanieXp0 = 0;
    std::uint32_t shotZhelanieXpWant = 0;
    bool shotZhelaniePending = false;
    bool showHud = false;
    // --no-crt: сырой кадр без пост-обработки (диагностика, пиксель-точные
    // сравнения скриншотов). Сама трубка — vk_renderer.h.
    bool noCrt = false;
    bool vrMode = false;
    float vrIpd = kDefaultIpd; // база стерео, метры ([sim/camera.h] — вывод там)
    // CLI сильнее сохранённого предпочтения: флаг просят на ОДИН запуск —
    // тот же закон, что у --no-crt.
    bool cliVrSet = false;
    bool cliIpdSet = false;
    bool mirrorVerify = false;
    bool profWanted = false;
    const char* profPath = nullptr;
    const char* saveDirCli = nullptr;
    bool windowFront = false;
    bool cliSoundSet = false;
    bool cliSound = false;
    std::uint32_t mirrorFrame = 0;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--shot" && i + 1 < argc) shotPath = argv[++i];
        else if (a == "--frames" && i + 1 < argc) shotFrames = std::atoi(argv[++i]);
        else if (a == "--ride" && i + 1 < argc) shotRide = std::atoi(argv[++i]);
        else if (a == "--floor" && i + 1 < argc) {
            shotFloor = std::atoi(argv[++i]);
            shotFloorWanted = true;
        }
        else if (a == "--lift" && i + 1 < argc) {
            shotLift = std::atoi(argv[++i]);
            shotLiftWanted = true;
        }
        else if (a == "--no-hud" || a == "--nohud") showHud = false;
        else if (a == "--no-crt" || a == "--nocrt") noCrt = true;
        else if (a == "--window-front") windowFront = true;
        else if (a == "--sound") { cliSound = true; cliSoundSet = true; }
        else if (a == "--no-sound" || a == "--nosound") { cliSound = false; cliSoundSet = true; }
        else if (a == "--vr" || a == "--sbs") { vrMode = true; cliVrSet = true; }
        else if (a == "--ipd" && i + 1 < argc) {
            const float ipd = static_cast<float>(std::atof(argv[++i]));
            if (std::isfinite(ipd)) {
                vrIpd = std::clamp(ipd, kMinIpd, kMaxIpd);
                cliIpdSet = true;
            }
        }
        else if (a == "--mirror-verify") mirrorVerify = true;
        else if (a == "--prof") {
            profWanted = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') profPath = argv[++i];
        }
        else if (a == "--pos" && i + 3 < argc) {
            customPos.x = static_cast<float>(std::atof(argv[++i]));
            customPos.y = static_cast<float>(std::atof(argv[++i]));
            customPos.z = static_cast<float>(std::atof(argv[++i]));
            hasCustomPos = true;
        }
        else if ((a == "--yaw" || a == "--pitch") && i + 1 < argc) {
            const float v = static_cast<float>(std::atof(argv[++i]));
            if (std::isfinite(v)) {
                (a == "--yaw" ? customYaw : customPitch) = v;
                hasCustomAng = true;
            }
        }
        else if (a == "--orbit") { shotOrbit = true; }
        else if (a == "--action" && i + 1 < argc) { shotAction = argv[++i]; }
        else if (a == "--exec" && i + 1 < argc) { execScript = argv[++i]; }
        else if ((a == "--save-dir" || a == "--pref-dir") && i + 1 < argc) {
            saveDirCli = argv[++i];
        }
    }
    if (!shotFloorWanted && shotAction == "net" && floor_catalog().claimed(6)) {
        shotFloor = 6;
        shotFloorWanted = true;
    }
    if (shotFloorWanted && !floor_catalog().claimed(shotFloor)) {
        std::fprintf(stderr,
                     "[floors] --floor %d: этаж не заявлен ни одним модулем; "
                     "старт на этаже %d\n",
                     shotFloor, game::start_floor_number());
        shotFloorWanted = false;
    }
    const int startFloor =
        shotFloorWanted ? shotFloor : game::start_floor_number();
    shotFloorWanted = false;
    const bool autoStand = (shotPath != nullptr) || (shotAction == "net");

    // прибор --shot пишет рядом с собой: в каталоге пользователя он затёр бы слот игрока и гонялся бы с другой линией
    char* const sdlPref = autoStand ? nullptr : SDL_GetPrefPath("TenevikGames", "gigahrush2");
    const giga::app::AppPaths paths = giga::app::init_app_paths(saveDirCli, sdlPref);
    SDL_free(sdlPref);

    giga::app::CrashBuildInfo crashBuild{};
    crashBuild.buildKind = kBuildKind;
    giga::app::crash_log_install(paths.crash_log_file().c_str(), crashBuild);
    giga::app::crash_log_set_context(0, 0, g_saveSlot,
                                     shotPath ? "shot_init" : "startup");

    if (profWanted) {
        const std::string defaultProf = paths.prof_log_file();
        const char* path = profPath ? profPath : defaultProf.c_str();
        std::printf("[prof] профиль пишется в %s\n", path);
        std::fflush(stdout);
        std::FILE* redirected = nullptr;
#ifdef _WIN32
        redirected =
            _wfreopen(giga::app::fs_path_from_utf8(path).c_str(), L"w", stderr);
#else
        redirected = std::freopen(path, "w", stderr);
#endif
        if (redirected == nullptr) {
            std::printf("[prof] НЕ УДАЛОСЬ открыть %s — профиль остаётся в stderr\n",
                        path);
        } else {
            // _IONBF, не _IOLBF: CRT MSVC считает _IOLBF полной буферизацией, и убитый процесс теряет профиль
            std::setvbuf(stderr, nullptr, _IONBF, 0);
            g_profOn = true;
            std::fprintf(stderr, "[build] gigahrush2 собран %s %s\n", __DATE__,
                         __TIME__);
        }
    }

    std::fprintf(stderr, "[build] %s\n", kBuildKind);
    std::fprintf(stderr, "[paths] pref=%s (%s) save=%s writable=%s\n",
                 paths.prefDir.c_str(),
                 giga::app::path_origin_name(paths.origin),
                 paths.saveDir.c_str(),
                 paths.prefDirWritable ? "yes" : "NO");
    std::fprintf(stderr, "[crash] handler installed -> %s\n",
                 giga::app::crash_log_path());

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    const std::string shaderDir = resolve_shader_dir();
    std::fprintf(stderr, "[build] шейдеры: %s\n", shaderDir.c_str());

    const bool windowAside = autoStand && !windowFront;
    SDL_WindowFlags winFlags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE;
    if (windowAside) winFlags |= SDL_WINDOW_NOT_FOCUSABLE;
    SDL_Window* window =
        SDL_CreateWindow("gigahrush2 — voxel core", kWinW, kWinH, winFlags);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    if (windowAside) {
        SDL_Rect bounds{};
        if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &bounds)) {
            SDL_SetWindowPosition(window, bounds.x + bounds.w - 160,
                                  bounds.y + bounds.h - 110);
        }
    }

    gpu::VulkanDevice device;
#ifdef NDEBUG
    const bool wantValidation = false;
#else
    const bool wantValidation = true;
#endif
    if (!device.init(window, wantValidation)) {
        std::fprintf(stderr, "Vulkan device init failed\n");
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    giga::app::crash_log_set_gpu(device.props.deviceName, device.props.driverVersion,
                                 device.props.apiVersion);
    giga::app::crash_log_breadcrumb("vk", "device initialized");

    gpu::VulkanRenderer renderer;
    if (!renderer.init(device, window, shaderDir.c_str())) {
        std::fprintf(stderr, "Renderer init failed\n");
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    giga::app::crash_log_breadcrumb("vk", "renderer initialized");

    renderer.crtEnabled = !noCrt;

    gpu::GpuLightGrid lightGrid;
    if (!lightGrid.init(&device, shaderDir.c_str())) {
        std::fprintf(stderr, "[light-grid] pass init failed\n");
    }

    gpu::VoxelMirror voxelMirror;
    if (!voxelMirror.init(device)) {
        std::fprintf(stderr, "Voxel mirror init failed\n");
        lightGrid.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    const std::string uiCfgPathEarly = giga::app::app_paths().ui_config_file();
    UiConfig uiCfg{};
    const bool uiCfgLoaded = ui_cfg_load(uiCfgPathEarly.c_str(), uiCfg, true);
    if (uiCfg.hasTexMipSkip) {
        char skipBuf[8];
        std::snprintf(skipBuf, sizeof skipBuf, "%d", uiCfg.texMipSkip);
        SDL_setenv_unsafe("GIGA_TEX_MIP_SKIP", skipBuf, 0);
    }

    gpu::MaterialTextures materialTex;
    if (!materialTex.init(device, lightGrid.descriptor_set_layout(),
                       voxelMirror.shadow_set_layout())) {
        std::fprintf(stderr, "Cube pass init failed\n");
        voxelMirror.destroy();
        lightGrid.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    gpu::RaymarchPass raymarchPass;
    if (!raymarchPass.init(device, renderer.renderPass, shaderDir.c_str(),
                           voxelMirror, materialTex,
                           lightGrid.descriptor_set_layout())) {
        std::fprintf(stderr, "Raymarch pass init failed\n");
        voxelMirror.destroy();
        materialTex.destroy();
        lightGrid.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    gpu::PropPass propPass;
    if (!propPass.init(&device, materialTex.pipeline_layout(),
                       renderer.renderPass, shaderDir.c_str(),
                       materialTex.textured()
                           ? materialTex.texture_descriptor_set()
                           : VK_NULL_HANDLE)) {
        std::fprintf(stderr, "Mesh pass (props + bodies) init failed\n");
        propPass.destroy();
        raymarchPass.destroy();
        voxelMirror.destroy();
        materialTex.destroy();
        lightGrid.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    gpu::GpuCullPass cullPass;
    if (!cullPass.init(&device, shaderDir.c_str())) {
        std::fprintf(stderr, "[cull] pass init failed (continuing without GPU culling)\n");
    }

    // GPU-verlet antourage: hanging wires AND cloth sheets, one pass, one
    // compute shader — a chain is a lattice at H=1 ([render/verlet_pass.h]).
    gpu::VerletPass verletPass;
    if (!verletPass.init(&device, renderer.renderPass, shaderDir.c_str(),
                         voxelMirror.masks_buffer(), voxelMirror.types_buffer(),
                         lightGrid.descriptor_set_layout())) {
        std::fprintf(stderr,
                     "[verlet] pass init failed (continuing without antourage "
                     "verlet)\n");
    }

    gpu::GpuMediumPass mediumPass;
    if (!mediumPass.init(&device, shaderDir.c_str(), voxelMirror)) {
        std::fprintf(stderr,
                     "[medium] pass init failed (continuing without automaton)\n");
    }
    std::uint64_t mediumSubstepsDone = 0;

    std::vector<vec3> dripEmitters;
    std::vector<game::DetachedPiece> antourageFalling;


    gpu::ImGuiLayer hud;
    if (!hud.init(device, window, renderer.postRenderPass,
                  static_cast<std::uint32_t>(renderer.swap().images.size()))) {
        std::fprintf(stderr, "ImGui init failed\n");
        raymarchPass.destroy();
        voxelMirror.destroy();
        materialTex.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    // U2.1: живой CRT-кадр загрузки в swapchain без 3D-сцены, чтобы вместо
    // чёрного зависшего окна игрок видел прогресс инициализации / поездки.
    auto draw_loading_frame = [&](const char* statusText, float progress) {
        if (autoStand) return;
        SDL_PumpEvents();
        if (!renderer.begin_frame(window, 0.0f, 0.0f, 0.0f)) return;
        VkCommandBuffer lcmd = renderer.current_cmd();
        for (std::uint32_t p = 0; p < gpu::kGpuPassCount; ++p) {
            const auto gp = static_cast<gpu::GpuPass>(p);
            if (gp == gpu::GpuPass::Hud) continue;
            renderer.timer.pass_begin(lcmd, gp);
            renderer.timer.pass_end(lcmd, gp);
        }
        renderer.begin_post_pass();
        hud.begin_frame();
        {
            const ImGuiIO& io = ImGui::GetIO();
            ImDrawList* bdl = ImGui::GetBackgroundDrawList();
            bdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize,
                               crt::kBackdropU32);
            ImGui::SetNextWindowPos(
                ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::Begin("##loading", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoInputs);
            ImGui::TextColored(crt::kPhosphor,
                               "ГИГАХРУЩ 2 // ИНИЦИАЛИЗАЦИЯ СЕКТОРА");
            ImGui::Separator();
            ImGui::TextColored(crt::kAmber, "%s",
                               statusText ? statusText : "ЗАГРУЗКА...");
            ImGui::Spacing();
            const float p =
                progress < 0.0f ? 0.0f : (progress > 1.0f ? 1.0f : progress);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kPhosphor);
            ImGui::ProgressBar(p, ImVec2(380.0f, 14.0f), "");
            ImGui::PopStyleColor();
            ImGui::End();
        }
        renderer.timer.pass_begin(lcmd, gpu::GpuPass::Hud);
        hud.render(lcmd);
        renderer.timer.pass_end(lcmd, gpu::GpuPass::Hud);
        renderer.end_frame(window);
    };
    draw_loading_frame("ИНИЦИАЛИЗАЦИЯ СЛУЖЕБНЫХ СЕКТОРОВ...", 0.15f);

    // --- World + ECS setup -------------------------------------------------
    // Build the world population-first, then embody the player from it ([npcs.md]).
    LevelStack stack;
    Registry reg;
    game::NpcPool pool;
    pool.init();
    pool.set_recycling(true);
    game::MacroSim macroSim;
    game::MacroParams macroParams = game::MacroParams::world_calendar();
    game::MacroStats macroStats{};  // last macro tick's tallies, for the HUD
    macroSim.init();
    game::FactionRelations factionRel = game::kBaseFactionMatrix;
    game::RelationTick relTick{};   // last drain's tallies, for the HUD
    game::BoiTally boiWindow{};
    game::PlaceWindow hodWindow{};
    game::EventBus& bus = reg.ctx().emplace<game::EventBus>();
    bus.init();
    std::uint64_t supplyAuditAt = 0;
    std::uint32_t supplyMoved = 0;
    game::Chronicle chron;
    chron.init();
    game::NoiseField noiseField;
    game::FloorRegistry registry;

    game::FloorStreamer streamer;

    game::RebakeScheduler nav;
    nav.set_light_cache(
        [](std::uint64_t key, game::LightVisBake& out) -> bool {
            char path[1024];
            light_vis_cache_path(key, path, sizeof path);
            std::vector<std::uint8_t> bytes;
            if (!read_bytes_file(bytes, path)) return false;
            return game::light_vis_cache_decode(bytes.data(), bytes.size(),
                                                key, out);
        },
        [](std::uint64_t key, const game::LightVisBake& b) {
            auto bytes = std::make_shared<std::vector<std::uint8_t>>();
            game::light_vis_cache_encode(b, key, *bytes);
            char path[1024];
            light_vis_cache_path(key, path, sizeof path);
            std::string p(path);
            flush_light_vis_store();
            g_lightVisStorePending = std::async(
                std::launch::async, [bytes, p]() {
                    if (!write_bytes_file(*bytes, p.c_str()))
                        std::fprintf(stderr,
                                     "[lightvis] cache store FAILED: %s\n",
                                     p.c_str());
                    prune_light_vis_cache(16);
                });
        });

    int currentFloor = startFloor;                // in-game label of the live floor
    const game::FloorSpec* currentSpec = nullptr; // its rule-set (HUD only)

        game::Doors doors;              // НОВАЯ дверь: ГДЕ и ЧЕМ; состояний нет
    std::vector<std::uint32_t> doorDirty; // клетки тогглов активного слоя
    // Клетки, записанные одеванием порталов на входе этажа, и слой, в который
    // они записаны (он может быть ещё не активен — машинный путь лифта).
    std::vector<std::uint32_t> doorDirtyBuilt;
    LayerId doorDirtyBuiltLayer = kInvalidLayer;
    game::FloorRooms& floorRooms = reg.ctx().emplace<game::FloorRooms>();
    game::NetworkTopology floorNetwork;
    game::Focus g_focus;            // цель под прицелом этого кадра ([focus.h])
    auto craft_station_under_aim = [&]() -> game::InteractId {
        if (g_focus.what == game::Focus::What::Entity)
            if (const auto* ia = reg.try_get<game::Interactable>(g_focus.entity))
                return game::interact_craft_station(ia->row);
        return game::kNoInteract;
    };
    auto dress_lift_portals = [&](LayerId nl) {
        const game::FloorSpec* sp = spec_for_floor(currentFloor);
        if (sp == nullptr) return;
        doorDirtyBuiltLayer = nl;
        game::floor_dress_lift_portals(reg, stack.layer(nl), doors, currentFloor,
                                 *sp,
                                 streamer.floor_seed_of(registry, currentFloor),
                                 nl, doorDirtyBuilt);
    };
    bool doorWanted = false;        // E (единая интеракция), consumed once
    bool interactWanted = false;    // E, consumed by one sim step (Terminal / ControlPanel / Relief interact)
    bool throwWanted = false;       // Z, consumed by one sim step (player_throw_step)
    char elevDiagLine[160] = {};
    std::uint64_t elevDiagAt = 0;
    auto module_key_for = [&](int floorNo) {
        const game::FloorKind k = kind_for_floor(floorNo);
        return game::FloorModuleKey{
            static_cast<std::uint8_t>(k),
            streamer.floor_seed_of(registry, floorNo),
            game::module_gen_version(k)};
    };
    auto floor_entity_half = [&](LayerId nl, int floorNo,
                                 std::uint64_t tick) -> bool {
        game::FloorEntityState ents;
        const bool restored = take_pending_restore(floorNo, ents);
        floorNetwork.clear();
        game::clear_layer_props(reg, nl);
        if (restored) {
            const std::size_t np = game::spawn_prop_records(
                reg, stack.layer(nl), nl, ents.props.data(),
                ents.props.size(), bus);
            game::spawn_corpse_records(reg, nl, floorNo, ents.corpses.data(),
                                       ents.corpses.size(),
                                       steer_frame_of(&stack.layer(nl).gravity()));
            game::spawn_pickup_records(reg, nl, ents.pickups.data(),
                                       ents.pickups.size());
            game::spawn_debris_records(reg, nl, floorNo, ents.debris.data(),
                                       ents.debris.size());
            game::restore_room_deltas(floorRooms, ents.roomDeltas);
            (void)game::floor_dress_network(
                reg, stack.layer(nl), floorRooms, nl, floorNo,
                streamer.floor_seed_of(registry, floorNo), floorNetwork);
            std::fprintf(stderr,
                         "[persist] floor %d entities RESTORED: %zu props, "
                         "%zu corpses, %zu pickups, %zu debris, "
                         "%zu room deltas\n",
                         floorNo, np, ents.corpses.size(),
                         ents.pickups.size(), ents.debris.size(),
                         ents.roomDeltas.size());
        } else {
            refresh_floor_containers(reg, stack.layer(nl), floorNo, nl);
            seed_floor_props(reg, stack.layer(nl), floorNo, nl,
                             streamer.floor_seed_of(registry, floorNo),
                             floorRooms, tick, &floorNetwork);
        }
        const game::PinTally pins = game::prop_pins_sync(reg, stack);
        const game::BodiesPlaced bodies = game::place_bodies_safely(reg, stack.layer(nl), nl);
        std::fprintf(stderr,
                     "[твердь] этаж %d: пропы на якоре +%u, закреплено %u, атомов %llu | "
                     "тел в тверди %u: вышло в габарите %u, переставлено в клетку %u\n",
                     floorNo, pins.added, pins.props,
                     static_cast<unsigned long long>(pins.atoms), bodies.inSolid,
                     bodies.slid, bodies.placed);
        const auto tL0 = std::chrono::steady_clock::now();
        floor_light_rebuild(reg, stack.layer(nl), floorNo, nl);
        std::fprintf(stderr,
                     "[entry] light rebuild %.0f ms (emitter field + material "
                     "bake + static table)\n",
                     std::chrono::duration<float, std::milli>(
                         std::chrono::steady_clock::now() - tL0)
                         .count());
        return restored;
    };
    // Флаг «текущее прибытие — restore»: пишет floor_entity_half на каждом
    // прибытии, читает шаг дверей (dress только на generate).
    bool arrivedRestored = false;

    Entity player = entt::null;

    auto register_and_seed_modules = [&]() {
        streamer.init(stack, /*keepRadius=*/0);
        // The registered building = the catalog's claims: every module folder's
        // own number (padic 4, blame 5, khrushi 6) and nothing else.
        for (int f = game::kMinFloor; f <= game::kMaxFloor; ++f) {
            const game::FloorDef* def = floor_catalog().claimed(f);
            if (!def) continue;
            // Vary the seed per floor so same-kind floors still differ.
            std::uint32_t fseed =
                1337u ^ (static_cast<std::uint32_t>(f) * 0x9e3779b9u);
            streamer.add_module(registry, f, def->kind, fseed);
        }
        macroSim.set_floors_from(registry);
        streamer.set_floor_restore([&streamer, &registry](World& w,
                                                          int floorNumber) {
            const game::FloorKind k = kind_for_floor(floorNumber);
            const game::FloorModuleKey key{
                static_cast<std::uint8_t>(k),
                streamer.floor_seed_of(registry, floorNumber),
                game::module_gen_version(k)};
            return apply_floor_file(w, floorNumber, key);
        });

        const std::uint32_t seeded = streamer.seed_all_modules(pool);
        std::fprintf(stderr, "[pop] seeded %u cold records across %u registered floors\n",
                     seeded, macroSim.floor_count());
        {
            std::uint32_t armed[game::kFactionCount] = {};
            std::uint32_t loaded[game::kFactionCount] = {};
            std::uint32_t all[game::kFactionCount] = {};
            for (game::NpcId id = 0; id < pool.count(); ++id) {
                if (!pool.alive(id)) continue;
                const std::uint16_t f = pool.faction(id);
                if (f >= game::kFactionCount) continue;
                ++all[f];
                game::ItemId gun = game::kInvalidItem;
                const game::Inventory& inv = pool.inventory(id);
                for (const game::ItemSlot& sl : inv.slots)
                    if (game::ranged_for_item(sl.item) &&
                        !game::ranged_is_thrown(sl.item)) {
                        gun = sl.item;
                        break;
                    }
                if (gun == game::kInvalidItem) continue;
                ++armed[f];
                const game::ItemId ammo = game::ranged_for_item(gun)->ammo;
                for (const game::ItemSlot& sl : inv.slots)
                    if (sl.item == ammo && sl.count > 0) {
                        ++loaded[f];
                        break;
                    }
            }
            std::fprintf(stderr,
                         "[pop] снаряжение (ствол/с патронами/всего): горожане "
                         "%u/%u/%u ликвидаторы %u/%u/%u культисты %u/%u/%u "
                         "учёные %u/%u/%u дикие %u/%u/%u\n",
                         armed[0], loaded[0], all[0], armed[1], loaded[1], all[1],
                         armed[2], loaded[2], all[2], armed[3], loaded[3], all[3],
                         armed[4], loaded[4], all[4]);
        }
    };

    auto load_floor_initial = [&](int floorNo, bool applyCliPose) {
        game::NpcId playerId = game::kInvalidNpc;
        game::LoadResult start =
            streamer.ensure_loaded(stack, registry, reg, pool, floorNo, playerId);
        player = start.player;
        currentFloor = floorNo;
        currentSpec = spec_for_floor(floorNo);
        if (player != entt::null) {
            game::pult_from_look(
                reg, player,
                steer_frame_of(&stack.layer(reg.get<Transform>(player).layer).gravity()));
            if (applyCliPose && hasCustomPos) reg.get<Transform>(player).pos = customPos;
            if (applyCliPose && hasCustomAng) {
                auto& cam = reg.get<Controller>(player);
                cam.yaw = customYaw;
                cam.pitch = customPitch;
            }
            LayerId l0 = reg.get<Transform>(player).layer;
            game::rooms_declare(floorRooms, currentFloor,
                                *spec_for_floor(currentFloor),
                                streamer.floor_seed_of(registry, currentFloor));
            game::rooms_bake_anchors(floorRooms, stack.layer(l0));
            refresh_floor_mobs(reg, stack.layer(l0), currentFloor, l0, /*tick*/ 0);
            arrivedRestored = floor_entity_half(l0, currentFloor, /*tick*/ 0);
            game::rooms_supply_rebuild(floorRooms, reg, l0);
            report_floor_places(reg, floorRooms, l0, currentFloor);
            game::floor_declare_doors(doors, currentFloor,
                               *spec_for_floor(currentFloor),
                               streamer.floor_seed_of(registry, currentFloor));
            if (!arrivedRestored) dress_lift_portals(l0);
            begin_floor_nav(stack.layer(l0), currentFloor, nav, &floorRooms, &doors,
                            false, floorNetwork.empty() ? nullptr : &floorNetwork);
            game::ai_init(reg, l0);
            if (propPass.ready()) {
                merge_ecs_prop_meshes(reg, l0, propPass,
                                      streamer.antourage_at_layer(registry, l0),
                                      stack.layer(l0), &dripEmitters);
                upload_wires(verletPass, streamer.antourage_at_layer(registry, l0));
                upload_cloths(verletPass, streamer.antourage_at_layer(registry, l0));
            }
        }
    };

    draw_loading_frame("ПОСЕВ НАСЕЛЕНИЯ И ЗАГРУЗКА ЭТАЖА...", 0.45f);
    if (giga::app::slot_recover(g_saveSlot)) (void)giga::app::slot_new_run(g_saveSlot);
    register_and_seed_modules();
    load_floor_initial(startFloor, /*applyCliPose=*/true);

    if (player == entt::null) {
        std::fprintf(stderr, "population seeding failed to embody a player\n");
        hud.destroy();
        raymarchPass.destroy();
        voxelMirror.destroy();
        materialTex.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    draw_loading_frame("СИНХРОНИЗАЦИЯ ВОКСЕЛЬНОЙ МАТРИЦЫ...", 0.85f);
    {
        World& w0 = stack.layer(reg.get<Transform>(player).layer);
        voxelMirror.upload_all(w0);
        if (mirrorVerify) voxelMirror.verify(w0);
    }

    InputState input;
    input.set_mouselook(true);
    // --shot — прибор: физический ввод заколочен целиком ([input.h] set_pinned).
    if (autoStand) {
        input.set_pinned(true);
        std::fprintf(stderr,
                     "[shot] ввод заколочен — мышь/стик/клавиши до камеры не "
                     "доходят\n");
        std::fprintf(stderr,
                     "[shot] окно %s\n",
                     windowAside ? "В СТОРОНЕ — без фокуса, без курсора, краем "
                                   "за угол (отменить: --window-front)"
                                 : "СПЕРЕДИ (--window-front): фокус и курсор "
                                   "забраны у рабочего стола");
    }
    SDL_SetWindowRelativeMouseMode(window, !windowAside);

    gpu::write_device_report(device, "после подъёма пассов");

    bool running = true;
    float simAccum = 0.0f;
    unsigned long long stuckDroppedTicks = 0;
    std::uint64_t prevTicks = SDL_GetPerformanceCounter();
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    bool fxCensusLive = false;

    float cubeMs = 0.0f;
    float bodyMs = 0.0f;

    // Sim tick index. Drives the wander stagger, which spreads the crowd's
    // steering across kWanderPeriod ticks with no per-agent scheduling state.
    std::uint64_t simTick = 0;
    std::uint32_t meleeHits = 0;   // cumulative, for the HUD
    std::uint32_t heardMobs = 0;
    game::PerceiveTick perceiveTick{};
    struct PerceiveSum {
        std::uint64_t bodies = 0, blind = 0, pairsNear = 0, pairsCone = 0;
        std::uint64_t rays = 0, occluded = 0, sawFoe = 0, heard = 0;
        std::uint64_t claimSight = 0, claimNoise = 0, scanned = 0;
    } perceiveSum{};
    std::uint64_t perceiveSumTicks = 0;
    game::LookTick lookTick{};
    // The samosbor clock. One per live floor; the demo keeps one floor live, so one
    // clock, re-armed on arrival ([samosbor.h]).
    game::SamosborState samosbor{};
    game::samosbor_sync_floor(
        samosbor, streamer.floor_seed_of(registry, currentFloor), currentFloor,
        simTick);
    std::uint32_t samosborCycles = 0;
    std::int16_t samosborDamage = 0;
    game::CondView condView;
    condView.body = {&reg, &pool, &simTick, nullptr, &samosbor.phase, &stack,
                     &nav.light_vis(), &g_lampTable};
    condView.chron = &chron;
    condView.rel = &factionRel;
    reg.ctx().emplace<const game::BodyView*>(&condView.body);
    game::SaveState runState;
    char rumourLine[160] = {};
    std::uint64_t rumourAt = 0;
    const char* speechLine = nullptr;
    game::SpeechSituation speechSit = game::SpeechSituation::Ambient;
    game::SpeechMemory speechMem;
    std::uint64_t speechAt = 0;
    game::NeedsTick needs{};   // last step's report, for the HUD
    game::EncumbranceTick encumbrance{};
    // Прибор закона походки: визитов, оплаченных бегом, за окно строки `[темп]`.
    std::uint64_t runPaidVisits = 0;
    struct ShagWindow {
        std::uint32_t wish = 0, rising = 0, hit = 0;
        double vSum = 0.0, wantSum = 0.0;
        float vMin = 1e9f;
    } shag;
    int needsHpLost = 0;       // running total, so the HUD is not one tick
    game::RunLedger& ledger = runState.ledger;
    game::record_floor(ledger, currentFloor);
    auto camera_account = [&]() -> std::int32_t {
        const auto* nr = reg.valid(player) ? reg.try_get<game::NpcRef>(player) : nullptr;
        return nr != nullptr && pool.valid(nr->id) ? pool.account(nr->id) : 0;
    };
    bool saveWanted = false;
    bool loadWanted = false;
    bool newRunWanted = false;
    bool newRunWipeSlot = false;
    bool newRunEnterPlaying = false;
    bool newRunRetargetIntro = false;
    bool wireClockReset = false;
    bool clothClockReset = false;
    std::uint32_t playerDeaths = 0;
    DeathScreenCause lastPlayerDeathCause = DeathScreenCause::Unknown;
    bool runStartAutosaveWanted = false;
    bool samosborAutosaveWanted = false;
    bool pauseMenuReturnWanted = false;
    UiShell shell;
    shell.screen = autoStand ? AppScreen::Playing : AppScreen::Intro;
    IntroFx introFx;  // пиксельная сборка TENEVIK GAMES -> титул [intro_ui.h]
    if (shell.sim_frozen()) {
        input.set_mouselook(false);
        SDL_SetWindowRelativeMouseMode(window, false);
    }
    auto sync_mouse_capture = [&](bool on) {
        input.set_mouselook(on);
        SDL_SetWindowRelativeMouseMode(window, on);
    };
    auto menu_start_playing = [&]() {
        shell.screen = AppScreen::Playing;
        shell.menuPage = 0;
        shell.settingsTab = nullptr;
        sync_mouse_capture(true);
        giga::app::crash_log_set_context(currentFloor, simTick, g_saveSlot,
                                         "playing");
    };
    // What the last save or load actually said. A save that fails silently is a save the
    // player only finds out about by losing a run.
    char saveLine[96] = {};
    std::uint64_t saveLineAt = 0;
    std::int32_t containerTake = 0;   // roubles pulled out of crates
    std::uint32_t deaths = 0;
    std::uint32_t kills = 0;
    bool attackHeld = false;
    bool rmbHeld = false; // ПКМ-рука (two-hands.md)
    // Carve scratch + result, reused across ops so a carve allocates nothing
    // after warmup ([world/destruct.h]).
    CarveScratch carveScratch;
    CarveResult carveResult;
    // Macro cells the stain layer dirtied this tick ([world/stain.h]) — the
    // same debt CarveResult::dirtyCells carries, drained into the mirror below.
    std::vector<std::uint32_t> stainDirty;
    std::vector<std::uint32_t> excretedCells;
    // Combat → geometry seam ([combat.h]): bullets/melee propose, sim disposes
    // below on the sim clock, through the same path as the console carve row.
    game::CarveProposalQueue combatCarves;
    // Combat/impact → particle seam ([game/particles.h]): blood and sparks are
    // proposed as bursts during the sim step and drained into the GPU pool.
    game::ParticleBurstQueue particleBursts;

    bool reliefWanted = false;    // P — облегчение на месте, окном
    game::ItemId useItemWanted = game::kInvalidItem; // «Использовать» в инвентаре
    CraftUiRequest pendingCraftReq{};
    struct BarterUiPending {
        game::BarterOffer offer{};
        game::BarterTerms terms{};
        std::int64_t credit = 0;
        Entity partner = entt::null;
        game::NpcId theirId = game::kInvalidNpc;
        bool armed = false;
    };
    BarterUiPending pendingBarter{};
    int pendingRepairSlot = -1;
    game::InteractId pendingRepairStation = game::kNoInteract;
    TellerUiRequest pendingTeller{};
    char deedNote[128] = {};
    std::uint64_t deedNoteAt = 0;
    Entity deedBody = entt::null;
    const auto deed_say = [&](game::ServeRefusal r, game::VerbId v) {
        const game::ActionId a =
            v < game::kVerbCount ? game::kVerbAction[v] : game::kActionCount;
        const char* what = a < game::kActionCount ? game::kActionNames[a] : "?";
        if (r == game::ServeRefusal::None) {
            deedNote[0] = '\0';
            deedBody = player; // окно открыто сейчас — обрыв на следующем тике тоже слово

            std::fprintf(stderr, "[deed] начато: %s (%.1f с)\n", what,
                         static_cast<double>(game::kActionDurMs[a]) * 0.001);
            return;
        }
        std::snprintf(deedNote, sizeof deedNote, "%s",
                      game::serve_refusal_text(r));
        deedNoteAt = simTick;
        std::fprintf(stderr, "[deed] отказ: %s — %s\n", what, deedNote);
    };
    game::AiConfig aiCfg;
    aiCfg.enabled = true;   // utility AI live; brains attached in finish_floor_nav
    aiCfg.memory = true;    // second axis: needs a real AiMemory* at ai_step
    game::AiMemory aiMem;
    DiffusionDriver diffusionDriver;
    game::AiTick aiTick{};
    game::PlaceTick placeTick{};
    game::ServeTick serveTick{};
    // Накопители деяний на весь прогон — пара к `crowdDead` ниже: «замкнут ли
    // цикл» есть вопрос про ОТНОШЕНИЕ этих чисел, а не про любое из них.
    std::uint64_t voidPuddlesTotal = 0; // луж невольного слива — у любого тела
    std::uint64_t serveBeganTotal = 0, serveAppliedTotal = 0;
    double serveReliefTotal = 0.0; // окно-поток: доли очка за тик
    std::uint64_t serveByVerbTotal[game::kVerbCount] = {};
    game::PatrolTick patrolTick{};
    game::WanderTick wanderTick{};
    game::GuideTick guideTick{};
    // Приборы живут вне кадра: их векторы переиспользуются, иначе замер платит аллокацией за тик
    game::SteerProbe steerProbe{};
    std::uint64_t steerProbeLastPrint = 0;
    // ПРИБОР ВОСПРИЯТИЯ (--action zrenie). Тут же и по той же причине: векторы
    // кандидатов и слушателей переживают проходы.
    game::SightProbe sightProbe{};
    std::uint64_t sightProbeLastPrint = 0;
    std::uint64_t lastAimemLogTick = ~0ull;
    std::uint32_t crowdDead = 0;
    game::CraftingState crafting{};
    game::craft_init(crafting);
    std::uint32_t crafted = 0, scrapped = 0, recipesLearned = 0;

    game::Console console;
    if (!game::console_register_defaults(console))
        std::fprintf(stderr, "[console] duplicate default command REFUSED\n");
    static bool s_bloknetToggle = false;
    console.add({
        "bloknet",
        "bloknet",
        "открыть/закрыть локальную борду Хрущнет",
        [](game::ConsoleContext&, int, const char* const*, char* out, std::size_t cap) -> bool {
            s_bloknetToggle = true;
            std::snprintf(out, cap, "ХРУЩНЕТ: переключение терминала борды");
            return true;
        },
        nullptr
    });
    BloknetUiState bloknetUi{};
    bool showBloknet = false;
    int terminalTab = 0;
    audio::AudioSystem audioSys;
    const bool soundOn = cliSoundSet ? cliSound : !autoStand;
    if (soundOn)
        audioSys.init();
    else
        std::fprintf(stderr, "[audio] звук ВЫКЛЮЧЕН (%s) — устройство не открыто\n",
                     cliSoundSet ? "--no-sound" : "--shot; вернуть: --sound");

    game::ConsoleContext consoleCtx;
    bool showConsole = false;
    bool consoleFocus = false;
    InvUiState invUi;
    Entity lootEntity = entt::null;
    bool lootIsCorpse = false;
    // Бартер ([conversation.md]): экран обыска в deal-режиме против пул-строки
    // NPC. Метки — игровое состояние сделки, живут тут (виджет их рисует).
    bool lootIsBarter = false;
    game::NpcId convNpc = game::kInvalidNpc;   // собеседник (и партнёр сделки)
    Entity convEntity = entt::null;
    char convLine[512] = {};
    game::ConvState convState;
    int convAnswerWanted = -1;
    std::vector<JournalRow> journalRows;                   // последняя реплика в меню
    ConvUiState convUi{};
    game::BarterOffer barterOffer{};
    char dealLine[160] = {};
    Entity tellerEntity = entt::null;
    char consoleInput[256] = {};
    std::vector<std::string> consoleLog;
    std::vector<std::string> consoleHistory;
    int consoleHistPos = -1;
    int pendingTeleport = game::ConsoleContext::kNoRequest;
    int pendingLandHub = -1; // lattice hub for fast-travel land; -1 = keep x/y
    game::FastTravelState fastTravel;
    fastTravel.unlock(startFloor);

    game::KeybindTable binds;
    if (!game::keybind_register_defaults(binds))
        std::fprintf(stderr, "[keybind] duplicate default bind REFUSED\n");
    const std::string bindsPath = giga::app::app_paths().keybinds_file();
    {
        std::FILE* f = giga::app::fopen_utf8(bindsPath, "rb");
        if (f) {
            char text[4096];
            const std::size_t n = std::fread(text, 1, sizeof text - 1, f);
            text[n] = '\0';
            std::fclose(f);
            binds.parse(text);
        }
    }
    input.set_move_binds(game::keybind_move_binds(binds));
    auto save_binds = [&, bindsPath]() {
        char text[4096];
        const std::size_t n = binds.serialize(text, sizeof text);
        std::FILE* f = giga::app::fopen_utf8(bindsPath, "wb");
        if (!f) return;
        std::fwrite(text, 1, n, f);
        std::fclose(f);
    };
    // The rebind capture (settings, Controls tab): index of the row waiting
    // for a key, -1 when idle. Page index lives in UiShell::menuPage.
    int rebindCapture = -1;

    const std::string uiCfgPath = uiCfgPathEarly;
    bool fullscreenState = false;
    int texMipSkipState = uiCfg.hasTexMipSkip
                              ? uiCfg.texMipSkip
                              : static_cast<int>(materialTex.mip_skip());
    auto save_ui_cfg = [&, uiCfgPath]() {
        UiConfig out{};
        out.vrMode = vrMode;
        out.vrIpd = vrIpd;
        out.crtEnabled = renderer.crtEnabled;
        out.fullscreen = fullscreenState;
        out.texMipSkip = texMipSkipState;
        out.crtScanline = renderer.scanlineIntensity;
        out.crtCurvature = renderer.crtCurvature;
        out.crtVignette = renderer.vignettePower;
        const audio::AudioConfig& ac = audioSys.mixer().config();
        out.volMaster = ac.masterGain;
        out.volSfx = ac.sfxGain;
        out.volAmbient = ac.ambientGain;
        (void)ui_cfg_save(uiCfgPath.c_str(), out);
    };
    if (uiCfgLoaded) {
        if (uiCfg.hasCrt && !noCrt) renderer.crtEnabled = uiCfg.crtEnabled;
        if (uiCfg.hasVr && !cliVrSet) vrMode = uiCfg.vrMode;
        if (uiCfg.hasIpd && !cliIpdSet) vrIpd = uiCfg.vrIpd;
        if (uiCfg.hasFullscreen) fullscreenState = uiCfg.fullscreen;
        renderer.scanlineIntensity = uiCfg.crtScanline;
        renderer.crtCurvature = uiCfg.crtCurvature;
        renderer.vignettePower = uiCfg.crtVignette;
        if (uiCfg.hasVolMaster) audioSys.mixer().config().masterGain = uiCfg.volMaster;
        if (uiCfg.hasVolSfx) audioSys.mixer().config().sfxGain = uiCfg.volSfx;
        if (uiCfg.hasVolAmbient) audioSys.mixer().config().ambientGain = uiCfg.volAmbient;
        if (fullscreenState && shotPath) {
            std::fprintf(stderr,
                         "[shot] fullscreen из gigahrush2.ui ОТКЛОНЁН — "
                         "замер держит окно %dx%d\n",
                         kWinW, kWinH);
        } else if (fullscreenState) {
            SDL_SetWindowFullscreen(window, true);
        }
    }
    auto draw_settings_page = [&]() {
        SettingsCtx sctx;
        sctx.binds = &binds;
        sctx.rebindCapture = &rebindCapture;
        sctx.crtEnabled = &renderer.crtEnabled;
        sctx.vrMode = &vrMode;
        sctx.vrIpd = &vrIpd;
        sctx.fullscreen = &fullscreenState;
        sctx.audio = &audioSys.mixer().config();
        sctx.texMipSkip = &texMipSkipState;
        sctx.activeTexMipSkip = static_cast<int>(materialTex.mip_skip());
        sctx.crtScanline = &renderer.scanlineIntensity;
        sctx.crtCurvature = &renderer.crtCurvature;
        sctx.crtVignette = &renderer.vignettePower;
        const SettingsRequest sreq =
            settings_ui_draw(sctx, shell.settingsTab);
        shell.settingsTab = nullptr;
        if (sreq.bindsReset) {
            binds.clear();
            game::keybind_register_defaults(binds);
            save_binds();
            input.set_move_binds(game::keybind_move_binds(binds));
            rebindCapture = -1;
        }
        if (sreq.uiChanged) {
            SDL_SetWindowFullscreen(window, fullscreenState);
            save_ui_cfg();
        }
    };
    // The display name of an action's current key, for menu rows and HUD
    // prompts — so a rebind renames every hint with no further edit.
    auto bind_key = [&](const char* action) -> const char* {
        const game::KeyBind* kb = binds.find(action);
        const char* name =
            kb ? SDL_GetScancodeName(static_cast<SDL_Scancode>(kb->scancode))
               : "";
        return (name && *name) ? name : "?";
    };
    bool godWanted = false;
    auto refresh_console_ctx = [&]() {
        consoleCtx.cond = &condView;
        consoleCtx.ecs = &reg;
        consoleCtx.pool = &pool;
        consoleCtx.bus = &bus;
        consoleCtx.stack = &stack;
        consoleCtx.floors = &registry;
        consoleCtx.catalog = &floor_catalog();
        consoleCtx.player = player;
        consoleCtx.currentFloor = currentFloor;
        consoleCtx.tick = simTick;
        consoleCtx.fastTravel = &fastTravel;
        consoleCtx.godWanted = &godWanted;   // Б4: неуязвимость переживает тело
        consoleCtx.instances = &g_itemInstances;
        consoleCtx.streamer = &streamer;
        consoleCtx.macro = &macroSim;
        consoleCtx.network = nav.network();
    };
    auto conv_ctx = [&]() {
        game::ConvContext c;
        c.cond = &condView;
        c.reg = &reg;
        c.pool = &pool;
        c.player = player;
        c.npcBody = convEntity;
        c.npc = convNpc;
        c.speech = &speechMem;
        c.seed = giga::hash2(convNpc, static_cast<std::uint32_t>(simTick / kSimHz));
        c.desires = &g_desires;
        c.bus = &bus;
        c.tick = simTick;
        c.line = convLine;
        c.lineCap = sizeof convLine;
        return c;
    };
    auto conv_log = [&](const char* what) {
        char answers[512] = "";
        int at = 0;
        game::ConvOption opts[game::kConvMaxOptions];
        const game::ConvContext c = conv_ctx();
        const std::size_t n =
            game::conv_options(c, convState, opts, game::kConvMaxOptions);
        for (std::size_t i = 0;
             i < n && at >= 0 && static_cast<std::size_t>(at) < sizeof answers; ++i)
            at += std::snprintf(answers + at, sizeof answers - static_cast<std::size_t>(at),
                                " %zu) %s%s", i + 1, opts[i].label,
                                opts[i].marked ? " !" : "");
        std::fprintf(stderr,
                     "[разговор] t=%llu %s: собеседник #%u (%s), узел %s | «%s» | ответы:%s\n",
                     static_cast<unsigned long long>(simTick), what,
                     static_cast<unsigned>(convNpc),
                     pool.valid(convNpc)
                         ? game::faction_token(static_cast<game::Faction>(
                               pool.faction(convNpc) % game::kFactionCount))
                         : "?",
                     convState.node < game::kDialogueCount
                         ? game::kDialogueIds[convState.node]
                         : "конец",
                     convLine, n != 0 ? answers : " нет");
    };
    auto conv_door_label = [&](const game::ConvStep& step, char* out, std::size_t cap) {
        if (step.door == game::ConvDoor::Program && step.program < game::kProgramCount)
            std::snprintf(out, cap, "%s.%s", game::kProgramIds[step.program],
                          game::program_move_name(step.program, step.move));
        else
            std::snprintf(out, cap, "%s",
                          game::kConvDoorNames[static_cast<std::size_t>(step.door)]);
    };
    auto conv_leave_table = [&]() {
        game::ConvContext c = conv_ctx();
        const game::ConvStep step = game::conv_leave(c, convState);
        if (!step.chosen) return;
        char door[64];
        conv_door_label(step, door, sizeof door);
        std::fprintf(stderr, "[разговор] t=%llu ушёл из-за стола: дверь %s, итог %s\n",
                     static_cast<unsigned long long>(simTick), door,
                     game::dialogue_said_name(step.door, step.program, step.move, step.said));
    };
    auto project_god_onto_body = [&]() {
        if (godWanted && reg.valid(player) && !reg.all_of<game::GodMode>(player))
            reg.emplace<game::GodMode>(player);
    };
    auto exec_command = [&](const char* line) {
        char msg[256];
        console.exec(consoleCtx, line, msg, sizeof msg);
        if (showConsole && msg[0]) consoleLog.push_back(msg);
    };

    bool rideAutosaveArmed = false;
    game::SaveState rideAutosaveSnap;
    auto fill_run_state = [&]() -> bool {
        const game::NpcRef* nr =
            reg.valid(player) ? reg.try_get<game::NpcRef>(player) : nullptr;
        if (!nr || !pool.valid(nr->id)) return false;
        const vec3& sp = reg.get<Transform>(player).pos;
        runState.player.clock = pool.needs(nr->id);
        runState.player.inv = pool.inventory(nr->id);
        runState.player.hp = pool.hp(nr->id);
        runState.player.maxHp = pool.max_hp(nr->id);
        // The equip DECISIONS ride the snapshot ([save.h] eq) — the player
        // decided by hand, a load must not re-decide for them.
        if (const auto* peqS = reg.try_get<game::Equipped>(player))
            runState.player.eq = *peqS;
        else
            runState.player.eq = game::Equipped{};
        // The SIGNED floor, explicitly: NpcPool::floor() is the seeding label
        // and LayerId is a recycled storage slot. [save.h]
        runState.player.floorNumber = currentFloor;
        runState.player.pos = sp;
        const Look* sl = reg.try_get<const Look>(player);
        runState.player.look = sl != nullptr ? sl->dir : vec3{};
        runState.craft = crafting;
        if (const game::PlayerRanged* pr = reg.try_get<game::PlayerRanged>(player)) {
            runState.hasRanged = 1;
            runState.ranged = *pr;
        } else {
            runState.hasRanged = 0;
            runState.ranged = game::PlayerRanged{};
        }
        runState.kills = kills;
        runState.simTick = simTick;
        if (const auto* act = reg.try_get<game::Acting>(player))
            runState.acting = *act;
        else
            runState.acting = game::Acting{};
        if (const auto* fx = reg.try_get<game::EffectSlots>(player))
            runState.effects = *fx;
        else
            runState.effects = game::EffectSlots{};
        runState.samosbor = samosbor;
        runState.fastTravel = fastTravel;
        game::sheets_to_rows(reg, pool);
        pool.save_rows(runState.poolBlob);
        macroSim.save_state(runState.macroBlob);
        runState.factions = factionRel;
        chron.save_facts(runState.facts);
        runState.instances = g_itemInstances.rows;
        game::desire_sweep(g_desires, pool, simTick);
        runState.desires = g_desires.rows;
        return true;
    };
    std::vector<std::uint32_t> seamSyncMasks, seamSyncPages;
    // keep=false — этаж уходит: его клетки чужому этажу кадра не отдаём
    auto sync_seam = [&](LayerId layer, bool keep) {
        if (!mediumPass.ready() || layer == kInvalidLayer) return;
        World& w = stack.layer(layer);
        if (!voxelMirror.holds(w) || voxelMirror.entry_upload_pending()) return;
        if (!mediumPass.sync_world(
                w, voxelMirror, &seamSyncMasks,
                game::kMatMobileEmitterAny ? &seamSyncPages : nullptr,
                g_mobileEmitterField.mat.size() == kMacroCells
                    ? g_mobileEmitterField.mat.data()
                    : nullptr))
            std::fprintf(stderr, "[medium] сбор шва НЕ закрыт — файл этажа "
                                 "может отстать от автомата\n");
        if (!keep) {
            seamSyncMasks.clear();
            seamSyncPages.clear();
        }
    };
    auto save_run_now = [&](giga::app::AutosaveReason reason =
                                giga::app::AutosaveReason::Manual) -> bool {
        rideAutosaveArmed = false;
        const auto tFill0 = std::chrono::steady_clock::now();
        if (!fill_run_state()) return false;
        const LayerId pl = reg.get<Transform>(player).layer;
        sync_seam(pl, true);
        const auto tFill1 = std::chrono::steady_clock::now();
        {
            game::FloorEntityState ents;
            game::gather_floor_entities(reg, pl, currentFloor, ents,
                                        &floorRooms);
            const auto tGather = std::chrono::steady_clock::now();
            std::fprintf(stderr,
                         "[save] run: fill %.0f | gather %.0f ms\n",
                         std::chrono::duration<float, std::milli>(tFill1 -
                                                                  tFill0)
                             .count(),
                         std::chrono::duration<float, std::milli>(tGather -
                                                                  tFill1)
                             .count());
            if (!write_floor_file(stack.layer(pl), currentFloor, ents,
                                  module_key_for(currentFloor)))
                return false;
        }
        const bool ok = commit_run(runState);
        if (ok)
            giga::app::crash_log_breadcrumb(
                "save", giga::app::autosave_reason_tag(reason));
        return ok;
    };
    auto schedule_ride_autosave = [&]() {
        if (!fill_run_state()) return;
        rideAutosaveSnap = runState;
        rideAutosaveArmed = true;
    };

    LayerId activeLayer = reg.get<Transform>(player).layer;
    condView.body.liveLayer = &activeLayer;
    auto land_armed_autosave = [&]() {
        // Недолетевший автосейв прошлой поездки ложится до записи этажа: иначе снимок встретит этаж новее себя
        if (!rideAutosaveArmed) return;
        rideAutosaveArmed = false;
        flush_floor_write();
        if (commit_run(rideAutosaveSnap)) {
            giga::app::crash_log_breadcrumb("save", "lift_arrival_leave");
        } else {
            std::fprintf(stderr, "[save] ride autosave at leave FAILED\n");
        }
    };
    // Половина «покинуть этаж» — общая для синхронной поездки (do_ride) и
    // лифтовой машины (elevators-2x2.md): записи мира, файл этажа, AIMEM.
    auto leave_current_floor = [&](LayerId leaveLayer) {
        land_armed_autosave();
        sync_seam(leaveLayer, false);
        {
            game::FloorEntityState ents;
            game::gather_floor_entities(reg, leaveLayer, currentFloor, ents,
                                        &floorRooms);
            write_floor_file_async(stack.layer(leaveLayer), currentFloor,
                                   std::move(ents),
                                   module_key_for(currentFloor));
        }
        nav.forget_live_graph();
    };
    auto arrive_head = [&](game::RideResult ride, int landHub) -> LayerId {
        if (!ride.moved) return kInvalidLayer;
        doorDirty.clear();
        player = ride.player;
        currentFloor = ride.floor;
        if (landHub >= 0)
            fastTravel.unlock(currentFloor);
        game::record_floor(ledger, currentFloor);
        game::samosbor_sync_floor(
            samosbor, streamer.floor_seed_of(registry, currentFloor),
            currentFloor, simTick);
        diffusion_driver_on_floor_built(diffusionDriver,
                                        stack.layer(reg.get<Transform>(player).layer),
                                        reg.get<Transform>(player).layer);
        rumourLine[0] = 0;
        rumourAt = 0;
        game::noise_clear(noiseField);
        audioSys.stop_spatial();
        currentSpec = spec_for_floor(currentFloor);
        activeLayer = reg.get<Transform>(player).layer;
        return activeLayer;
    };
    auto arrive_refresh = [&](LayerId nl) {
        const auto tR0 = std::chrono::steady_clock::now();
        game::rooms_declare(floorRooms, currentFloor,
                            *spec_for_floor(currentFloor),
                            streamer.floor_seed_of(registry, currentFloor));
        game::rooms_bake_anchors(floorRooms, stack.layer(nl));
        const auto tR1 = std::chrono::steady_clock::now();
        refresh_floor_mobs(reg, stack.layer(nl), currentFloor, nl, simTick);
        const auto tR2 = std::chrono::steady_clock::now();
        arrivedRestored = floor_entity_half(nl, currentFloor, simTick);
        const auto tR3 = std::chrono::steady_clock::now();
        const auto ms = [](std::chrono::steady_clock::time_point a,
                           std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[entry] refresh: rooms %.0f | mobs %.0f | "
                     "entities+light %.0f ms\n",
                     ms(tR0, tR1), ms(tR1, tR2), ms(tR2, tR3));
        // Doors before the bake: all-open geometry into the bitsets. No
        // freeze — the worker owns a snapshot. [door.h, game/rebake.h]
    };
    auto arrive_doors_nav = [&](LayerId nl, bool machine = false) {
        const auto tD0 = std::chrono::steady_clock::now();
        game::rooms_supply_rebuild(floorRooms, reg, nl);
        report_floor_places(reg, floorRooms, nl, currentFloor);
        const auto tD1 = std::chrono::steady_clock::now();
        game::floor_declare_doors(doors, currentFloor,
                           *spec_for_floor(currentFloor),
                           streamer.floor_seed_of(registry, currentFloor));
        const auto tD2 = std::chrono::steady_clock::now();
        if (!arrivedRestored) dress_lift_portals(nl);
        const auto tD3 = std::chrono::steady_clock::now();
        begin_floor_nav(stack.layer(nl), currentFloor, nav, &floorRooms,
                        &doors, /*lightAsync=*/machine,
                        floorNetwork.empty() ? nullptr : &floorNetwork);
        const auto tD4 = std::chrono::steady_clock::now();
        const auto ms = [](std::chrono::steady_clock::time_point a,
                           std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[entry] doors+nav: supply %.0f | doors %.0f | "
                     "dress %.0f | nav-begin %.0f ms\n",
                     ms(tD0, tD1), ms(tD1, tD2), ms(tD2, tD3), ms(tD3, tD4));
    };
    auto arrive_upload = [&](LayerId nl, bool chunked = false) {
        const auto tU0 = std::chrono::steady_clock::now();
        if (chunked)
            voxelMirror.upload_entry_begin(stack.layer(nl));
        else
            voxelMirror.upload_all(stack.layer(nl));
        if (mirrorVerify && !chunked) voxelMirror.verify(stack.layer(nl));
        const auto tU1 = std::chrono::steady_clock::now();
        if (propPass.ready()) {
            merge_ecs_prop_meshes(reg, nl, propPass,
                                  streamer.antourage_at_layer(registry, nl),
                                  stack.layer(nl), &dripEmitters);
                upload_wires(verletPass, streamer.antourage_at_layer(registry, nl));
                upload_cloths(verletPass, streamer.antourage_at_layer(registry, nl));
        }
        const auto tU2 = std::chrono::steady_clock::now();
        game::place_body_safely(reg, stack.layer(nl), player);
        const auto tU3 = std::chrono::steady_clock::now();
        schedule_ride_autosave();
        const auto tU4 = std::chrono::steady_clock::now();
        const auto ms = [](std::chrono::steady_clock::time_point a,
                           std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[entry] upload: mirror %.0f | props+wires %.0f | "
                     "place %.0f | save-snap %.0f ms\n",
                     ms(tU0, tU1), ms(tU1, tU2), ms(tU2, tU3), ms(tU3, tU4));
    };
    enum class LiftRide : std::uint8_t {
        Idle,
        Prebuilding,
        SwapRefresh,   // 5d: шаги посадки — по кадру за шаг, за створкой
        SwapDoorsNav,  // двери+нав (свет синхронный — толстый кадр один)
        SwapUpload,    // зеркала GPU + автосейв
        WaitFresh
    };
    LiftRide liftRide = LiftRide::Idle;
    int liftFrom = 0;
    int liftDst = 0;
    int liftHub = -1;
    std::uint64_t liftT0 = 0; // сим-тик старта: строка [lift] ride + иллюзия
    auto lift_cabin_coord = [&](int floorNo, int hub) -> std::uint8_t {
        const game::FloorSpec* sp = spec_for_floor(floorNo);
        if (hub < 0 || sp == nullptr) return game::kArrivalCoord;
        return static_cast<std::uint8_t>(
            game::lift_entrance(sp->kind, floorNo, hub,
                                streamer.floor_seed_of(registry, floorNo))
                .h);
    };
    // порядок — ловушка: этаж отправления пишется после ухода груза кабины и до переобъявления комнат, назначение готовится до прибытия груза
    auto lift_swap = [&](int dst, int hub) -> game::RideResult {
        const int fromFloor = currentFloor;
        const LayerId fromLayer = activeLayer;
        const LayerId dstLayer = registry.layer_at(dst);
        game::RideResult ride;
        ride.player = player;
        ride.floor = fromFloor;
        ride.layer = fromLayer;
        static game::CabinCargo cargo;
        if (hub >= 0 && fromLayer != kInvalidLayer && reg.valid(player)) {
            const game::CabinCell fromCabin = game::ride_from_cell(
                reg, player, hub, lift_cabin_coord(fromFloor, hub),
                steer_frame_of(&stack.layer(fromLayer).gravity()));
            if (!game::elevator_cabin_powered(nav.network(), fromCabin, simTick)) {
                std::snprintf(deedNote, sizeof deedNote,
                              "Лифт обесточен — проверьте щиток");
                deedNoteAt = simTick;
                std::snprintf(elevDiagLine, sizeof elevDiagLine,
                              "Лифт обесточен — проверьте щиток");
                elevDiagAt = simTick;
                std::fprintf(stderr,
                             "[lift] отказ %d -> %d (хаб %d): кабина обесточена\n",
                             fromFloor, dst, hub);
                return ride;
            }
        }
        if (dstLayer == kInvalidLayer || dstLayer == fromLayer ||
            !streamer.cabin_depart(stack, registry, reg, pool, player,
                                   fromFloor, hub,
                                   lift_cabin_coord(fromFloor, hub), cargo))
            return ride;
        leave_current_floor(fromLayer);
        const game::FloorSpec* fromSpec = currentSpec;
        currentFloor = dst;
        currentSpec = spec_for_floor(dst);
        arrive_refresh(dstLayer);
        currentFloor = fromFloor;
        currentSpec = fromSpec;
        ride = streamer.cabin_arrive(stack, registry, reg, pool, cargo, dst,
                                     hub, lift_cabin_coord(dst, hub));
        streamer.keep_only(stack, registry, reg, pool, dst);
        std::fprintf(stderr,
                     "[lift] кабина %d -> %d (хаб %d): груз %zu (тел %u, прочего "
                     "%u); этаж %d записан со своего слоя %u\n",
                     fromFloor, dst, hub, cargo.e.size(), ride.movedBodies,
                     ride.movedOther, fromFloor, static_cast<unsigned>(fromLayer));
        return ride;
    };
    auto arrive_after_ride = [&](game::RideResult ride, int landHub,
                                 bool refreshed = false) -> bool {
        const auto t0 = std::chrono::steady_clock::now();
        const LayerId nl = arrive_head(ride, landHub);
        if (nl == kInvalidLayer) return false;
        const auto t1 = std::chrono::steady_clock::now();
        if (!refreshed) arrive_refresh(nl);
        const auto t2 = std::chrono::steady_clock::now();
        arrive_doors_nav(nl);
        const auto t3 = std::chrono::steady_clock::now();
        arrive_upload(nl);
        if (reg.valid(player) && liftRide == LiftRide::Idle) {
            const Transform& at = reg.get<Transform>(player);
            const int hub = game::fast_hub_at(
                wrap_macro(static_cast<int>(at.pos.x / kCellSize)),
                wrap_macro(static_cast<int>(at.pos.y / kCellSize)));
            if (hub >= 0) {
                liftRide = LiftRide::WaitFresh;
                liftFrom = currentFloor;
                liftDst = currentFloor;
                liftHub = hub;
                liftT0 = simTick;
            }
        }
        const auto t4 = std::chrono::steady_clock::now();
        const auto ms = [](std::chrono::steady_clock::time_point a,
                           std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[lift] arrive %d: %.0f ms (sync, one frame) = head %.0f "
                     "+ refresh %.0f + doors+nav %.0f + upload %.0f\n",
                     currentFloor, ms(t0, t4), ms(t0, t1), ms(t1, t2),
                     ms(t2, t3), ms(t3, t4));
        giga::app::crash_log_breadcrumb("lift", "arrive_after_ride");
        return true;
    };
    auto do_ride = [&](int target, int landHub = -1) -> bool {
        if (target == currentFloor ||
            registry.module_at(target) == game::kInvalidModule) {
            return false;
        }
        char loadMsg[96];
        std::snprintf(loadMsg, sizeof loadMsg, "ПЕРЕХОД НА ЭТАЖ %d...", target);
        draw_loading_frame(loadMsg, 0.45f);
        // Pass the player's durable record id so the destination crowd skips it
        // instead of spawning a second player.
        game::NpcId pid = reg.valid(player) ? reg.get<game::NpcRef>(player).id
                                            : game::kInvalidNpc;
        streamer.ensure_loaded(stack, registry, reg, pool, target, pid);
        const game::RideResult ride = lift_swap(target, landHub);
        if (!ride.moved) {
            streamer.keep_only(stack, registry, reg, pool, currentFloor);
            return false;
        }
        return arrive_after_ride(ride, landHub, /*refreshed=*/true);
    };

    LayerId liftSwapLayer = kInvalidLayer; // слой шагов посадки (5d)
    auto start_lift_ride = [&](int dst, int hub,
                               bool deferFallback = false) -> bool {
        if (liftRide != LiftRide::Idle) return false;
        if (hub >= 0 && activeLayer != kInvalidLayer && reg.valid(player)) {
            const game::CabinCell fromCabin = game::ride_from_cell(
                reg, player, hub, lift_cabin_coord(currentFloor, hub),
                steer_frame_of(&stack.layer(activeLayer).gravity()));
            if (!game::elevator_cabin_powered(nav.network(), fromCabin, simTick)) {
                std::snprintf(deedNote, sizeof deedNote,
                              "Лифт обесточен — проверьте щиток");
                deedNoteAt = simTick;
                std::snprintf(elevDiagLine, sizeof elevDiagLine,
                              "Лифт обесточен — проверьте щиток");
                elevDiagAt = simTick;
                std::fprintf(stderr,
                             "[lift] отказ %d -> %d (хаб %d): кабина обесточена\n",
                             currentFloor, dst, hub);
                return false;
            }
        }
        std::function<void()> job;
        if (!streamer.prebuild_begin(stack, registry, dst, job)) {
            if (deferFallback) {
                pendingTeleport = dst;
                pendingLandHub = hub;
                return true;
            }
            // Уже резидентен или нет слота — редкий дев-случай: честная
            // синхронная поездка тем же законом прибытия.
            return do_ride(dst, hub);
        }
        flush_floor_write();
        // Створка посадки зарастает — игрок заперт в кабине (механизм-API
        // новой двери; дренаж doorDirty — швом карва в топе кадра).
        if (hub >= 0 && hub < 4 && doors.lift[hub] != game::kNoPortal)
            game::door_close(stack.layer(activeLayer),
                             doors.list[doors.lift[hub]], reg, activeLayer,
                             doorDirty);
        nav.start_prebuild(std::move(job));
        liftRide = LiftRide::Prebuilding;
        liftFrom = currentFloor;
        liftDst = dst;
        liftHub = hub;
        liftT0 = simTick;
        giga::app::crash_log_set_context(currentFloor, simTick, g_saveSlot,
                                         "lift");
        giga::app::crash_log_breadcrumb("lift", "start_lift_ride");
        return true;
    };

    LayerId mediumLayer = kInvalidLayer;
    CameraMatrices lastCamMat{};

    // Полный сброс мира и рана на стартовый этаж (новая игра из меню или «Новый забег» из RunOver).
    auto reset_to_new_run = [&](bool wipeSlot, bool enterPlaying) {
        draw_loading_frame("СБРОС СЕКТОРА И ЗАГРУЗКА НОВОГО ЗАБЕГА...", 0.30f);
        nav.cancel();
        while (nav.baking()) {
            nav.step(simTick);
            SDL_Delay(2);
        }
        if (liftRide != LiftRide::Idle) {
            (void)nav.take_prebuilt();
            streamer.prebuild_cancel();
            liftRide = LiftRide::Idle;
            liftSwapLayer = kInvalidLayer;
        }
        rideAutosaveArmed = false;
        flush_floor_write();
        flush_light_vis_store();
        {
            std::lock_guard<std::mutex> lk(g_restoreMx);
            g_pendingRestore.clear();
        }
        if (wipeSlot) {
            char dir[1024];
            slot_dir_path(dir, sizeof dir, g_saveSlot);
            std::error_code ec;
            std::filesystem::remove_all(giga::app::fs_path_from_utf8(dir), ec);
        }
        if (giga::app::slot_recover(g_saveSlot)) (void)giga::app::slot_new_run(g_saveSlot);
        g_itemInstances.rows.clear();
        g_desires.rows.clear();
        streamer.unload(stack, registry, reg, pool, currentFloor);
        reg.clear();
        pool.init();
        pool.set_recycling(true);
        macroSim.init();
        macroStats = game::MacroStats{};
        factionRel = game::kBaseFactionMatrix;
        relTick = game::RelationTick{};
        boiWindow = game::BoiTally{};
        bus.init();
        chron.init();
        game::noise_clear(noiseField);
        audioSys.stop_spatial();
        stack = LevelStack{};
        registry = game::FloorRegistry{};
        streamer = game::FloorStreamer{};
        register_and_seed_modules();

        currentFloor = startFloor;
        runState = game::SaveState{};
        game::record_floor(ledger, currentFloor);
        simTick = 0;
        simAccum = 0.0f;
        samosbor = game::SamosborState{};
        game::samosbor_sync_floor(
            samosbor, streamer.floor_seed_of(registry, currentFloor),
            currentFloor, simTick);
        samosborCycles = 0;
        samosborDamage = 0;
        fastTravel = game::FastTravelState{};
        fastTravel.unlock(startFloor);
        game::craft_init(crafting);
        kills = 0;
        deaths = 0;
        playerDeaths = 0;
        lastPlayerDeathCause = DeathScreenCause::Unknown;
        runStartAutosaveWanted = false;
        samosborAutosaveWanted = false;
        pauseMenuReturnWanted = false;
        activeLayer = kInvalidLayer;
        floorNetwork.clear();
        doorDirty.clear();
        doorDirtyBuilt.clear();
        doorDirtyBuiltLayer = kInvalidLayer;
        elevDiagLine[0] = '\0';
        pendingTeleport = game::ConsoleContext::kNoRequest;
        pendingLandHub = -1;
        wireClockReset = true;
        clothClockReset = true;
        containerTake = 0;
        meleeHits = 0;
        crowdDead = 0;
        crafted = 0;
        scrapped = 0;
        recipesLearned = 0;
        needsHpLost = 0;
        aiMem = game::AiMemory{};
        rumourLine[0] = '\0';
        rumourAt = 0;
        speechLine = nullptr;
        speechAt = 0;
        saveLine[0] = '\0';
        saveLineAt = 0;
        deedNote[0] = '\0';
        deedNoteAt = 0;
        deedBody = entt::null;
        shell.close_window();
        showConsole = false;
        tellerEntity = entt::null;
        game::session_end(reg, convState.session);
        lootEntity = entt::null;
        lootIsCorpse = false;
        lootIsBarter = false;
        convNpc = game::kInvalidNpc;
        convState = game::ConvState{};
        convAnswerWanted = -1;
        convEntity = entt::null;
        barterOffer = game::BarterOffer{};
        attackHeld = false;
        rmbHeld = false;
        reliefWanted = false;
        useItemWanted = game::kInvalidItem;
        pendingCraftReq = CraftUiRequest{};
        pendingBarter = BarterUiPending{};
        pendingRepairSlot = -1;
        pendingTeller = TellerUiRequest{};
        throwWanted = false;
        saveWanted = false;
        loadWanted = false;
        antourageFalling.clear();
        dripEmitters.clear();
        mediumLayer = kInvalidLayer;
        if (mediumPass.ready()) mediumPass.clear_live();
        big_judge_reset();

        load_floor_initial(startFloor, /*applyCliPose=*/false);
        if (reg.valid(player)) {
            activeLayer = reg.get<Transform>(player).layer;
            diffusion_driver_on_floor_built(
                diffusionDriver, stack.layer(activeLayer), activeLayer);
            draw_loading_frame("СИНХРОНИЗАЦИЯ ВОКСЕЛЬНОЙ МАТРИЦЫ...", 0.85f);
            voxelMirror.upload_all(stack.layer(activeLayer));
            if (mirrorVerify) voxelMirror.verify(stack.layer(activeLayer));
        }
        lastCamMat = CameraMatrices{};
        if (enterPlaying) {
            menu_start_playing();
            if (!autoStand && !shotPath) runStartAutosaveWanted = true;
        } else {
            shell.screen = AppScreen::Menu;
            shell.menuPage = 0;
            shell.settingsTab = nullptr;
            sync_mouse_capture(false);
            giga::app::crash_log_set_context(currentFloor, simTick, g_saveSlot,
                                             "menu");
        }
    };

    auto perform_load_run = [&]() {
        flush_floor_write();
        flush_light_vis_store();
        loadWanted = false;
        if (!giga::app::slot_recover(g_saveSlot)) {
            std::snprintf(saveLine, sizeof(saveLine),
                          "загрузка отклонена: снимок слота не дописан (диск)");
            saveLineAt = simTick;
            std::fprintf(stderr, "[load] %s\n", saveLine);
            return;
        }

        char runPath[1024];
        run_save_path(runPath, sizeof runPath);
        game::SaveState in;
        game::SaveError err = game::SaveError::None;
        if (!read_run(in, runPath, err)) {
            if (err == game::SaveError::None)
                std::snprintf(saveLine, sizeof(saveLine), "нет файла сохранения (%s)",
                              runPath);
            else
                std::snprintf(saveLine, sizeof(saveLine), "загрузка отклонена: %s",
                              game::save_error_text(err));
            saveLineAt = simTick;
            std::fprintf(stderr, "[load] %s\n", saveLine);
            return;
        }
        if (!spec_for_floor(in.player.floorNumber)) {
            std::snprintf(saveLine, sizeof(saveLine),
                          "загрузка отклонена: этаж %d не зарегистрирован",
                          in.player.floorNumber);
            saveLineAt = simTick;
            std::fprintf(stderr, "[load] %s\n", saveLine);
            return;
        }
        // Останавливаем фоновый бейк/лифт — только после валидации файла.
        nav.cancel();
        while (nav.baking()) {
            nav.step(simTick);
            SDL_Delay(2);
        }
        if (liftRide != LiftRide::Idle) {
            (void)nav.take_prebuilt();
            streamer.prebuild_cancel();
            liftRide = LiftRide::Idle;
            liftSwapLayer = kInvalidLayer;
            std::lock_guard<std::mutex> lk(g_restoreMx);
            g_pendingRestore.clear();
        }
        (void)giga::app::slot_continue(g_saveSlot);
        g_itemInstances.rows = in.instances;
        g_desires.rows = in.desires;

        // Чистка транзиентного UI/мира — только после валидации файла.
        shell.close_window();
        showConsole = false;
        tellerEntity = entt::null;
        game::session_end(reg, convState.session);
        lootEntity = entt::null;
        lootIsCorpse = false;
        lootIsBarter = false;
        convNpc = game::kInvalidNpc;
        convState = game::ConvState{};
        convAnswerWanted = -1;
        convEntity = entt::null;
        barterOffer = game::BarterOffer{};
        attackHeld = false;
        rmbHeld = false;
        reliefWanted = false;
        useItemWanted = game::kInvalidItem;
        pendingCraftReq = CraftUiRequest{};
        pendingBarter = BarterUiPending{};
        pendingRepairSlot = -1;
        pendingTeller = TellerUiRequest{};
        throwWanted = false;
        saveWanted = false;
        rideAutosaveArmed = false;
        pendingTeleport = game::ConsoleContext::kNoRequest;
        pendingLandHub = -1;
        speechLine = nullptr;
        speechAt = 0;
        deedNote[0] = '\0';
        deedNoteAt = 0;
        deedBody = entt::null;
        elevDiagLine[0] = '\0';
        elevDiagAt = 0;
        doorDirty.clear();
        doorDirtyBuilt.clear();
        doorDirtyBuiltLayer = kInvalidLayer;
        aiMem = game::AiMemory{};
        antourageFalling.clear();
        dripEmitters.clear();
        mediumLayer = kInvalidLayer;
        if (mediumPass.ready()) mediumPass.clear_live();
        big_judge_reset();
        wireClockReset = true;
        clothClockReset = true;

        runState = in;
        mask_churn_report(g_maskChurnFloor);
        bus.clear();
        simTick = runState.simTick;
        const int savedFloor = runState.player.floorNumber;
        const vec3 savedPos = runState.player.pos;
        const vec3 savedLook = runState.player.look;
        std::uint8_t scx = 0, scy = 0, scz = 0;
        game::macro_cell_of(savedPos, scx, scy, scz);

        streamer.unload(stack, registry, reg, pool, currentFloor);
        pool.init();
        if (!runState.poolBlob.empty() &&
            pool.load_rows(runState.poolBlob.data(), runState.poolBlob.size())) {
            if (!runState.macroBlob.empty() &&
                !macroSim.load_state(runState.macroBlob.data(),
                                     runState.macroBlob.size()))
                std::fprintf(stderr,
                             "[load] macro blob refused; clock restarts\n");
            macroSim.set_floors_from(registry);
            factionRel = runState.factions;
        } else {
            std::fprintf(stderr,
                         "[load] pool blob refused; reseeding society\n");
            streamer.seed_all_modules(pool);
            g_itemInstances.rows.clear();
            g_desires.rows.clear();
        }
        game::NpcId pid = game::kInvalidNpc;
        for (game::NpcId i = 0; i < pool.count(); ++i)
            if (pool.is_player(i) && pool.alive(i)) {
                pid = i;
                break;
            }
        draw_loading_frame("ЗАГРУЗКА СОХРАНЕНИЯ: ГЕНЕРАЦИЯ ЭТАЖА...", 0.25f);
        const game::LoadResult lr = streamer.ensure_loaded(
            stack, registry, reg, pool, savedFloor, pid);
        currentFloor = savedFloor;
        currentSpec = spec_for_floor(currentFloor);
        const LayerId nl = lr.layer;
        activeLayer = nl;
        player = pid != game::kInvalidNpc
                     ? game::embody_as_player(reg, pool, pid, nl)
                     : lr.player;
        if (pid != game::kInvalidNpc) {
            streamer.add_body(registry, savedFloor, player);
            game::apply_player_snapshot(pool, pid, runState.player);
            reg.emplace_or_replace<game::Equipped>(player, runState.player.eq);
            game::sync_armour(reg, pool, player);
        }
        // Лист игрока штамповать нечем и незачем (v31): `embody_as_player`
        // уже положил его из загруженной строки, как любому телу.
        crafting = runState.craft;
        kills = runState.kills;
        if (reg.valid(player)) {
            if (runState.hasRanged)
                reg.emplace_or_replace<game::PlayerRanged>(player,
                                                             runState.ranged);
            else if (reg.all_of<game::PlayerRanged>(player))
                reg.remove<game::PlayerRanged>(player);
            if (runState.kills != 0u)
                reg.emplace_or_replace<game::PlayerMelee>(
                    player, game::PlayerMelee{runState.kills});
            else if (reg.all_of<game::PlayerMelee>(player))
                reg.remove<game::PlayerMelee>(player);
            if (game::acting_open(runState.acting, simTick))
                reg.emplace_or_replace<game::Acting>(player, runState.acting);
            else if (reg.all_of<game::Acting>(player))
                reg.remove<game::Acting>(player);
        }
        if (reg.valid(player) && game::effects_any(runState.effects, simTick))
            game::effect_restore(reg, player, runState.effects, simTick);
        samosbor = runState.samosbor;
        fastTravel = runState.fastTravel;
        if (!chron.load_facts(runState.facts.data(), runState.facts.size())) {
            std::fprintf(stderr,
                         "[load] летопись отвергнута (%zu фактов, порядок seq "
                         "не возрастает) — мир начинает помнить заново\n",
                         runState.facts.size());
            chron.init();
        }
        rumourLine[0] = 0;
        rumourAt = 0;
        game::noise_clear(noiseField);
        audioSys.stop_spatial();
        game::rooms_declare(floorRooms, currentFloor,
                            *spec_for_floor(currentFloor),
                            streamer.floor_seed_of(registry, currentFloor));
        game::rooms_bake_anchors(floorRooms, stack.layer(nl));
        refresh_floor_mobs(reg, stack.layer(nl), currentFloor, nl, simTick);
        arrivedRestored = floor_entity_half(nl, currentFloor, simTick);
        diffusion_driver_on_floor_built(diffusionDriver, stack.layer(nl), nl);
        game::rooms_supply_rebuild(floorRooms, reg, nl);
        report_floor_places(reg, floorRooms, nl, currentFloor);
        game::floor_declare_doors(doors, currentFloor,
                           *spec_for_floor(currentFloor),
                           streamer.floor_seed_of(registry, currentFloor));
        if (!arrivedRestored) dress_lift_portals(nl);
        draw_loading_frame("ЗАГРУЗКА СОХРАНЕНИЯ: НАВИГАЦИЯ И СВЕТ...", 0.60f);
        begin_floor_nav(stack.layer(nl), currentFloor, nav, &floorRooms, &doors,
                        false, floorNetwork.empty() ? nullptr : &floorNetwork);
        draw_loading_frame("ЗАГРУЗКА СОХРАНЕНИЯ: ЗЕРКАЛО ВОКСЕЛЕЙ...", 0.85f);
        if (propPass.ready()) {
            merge_ecs_prop_meshes(reg, nl, propPass,
                                  streamer.antourage_at_layer(registry, nl),
                                  stack.layer(nl), &dripEmitters);
            upload_wires(verletPass, streamer.antourage_at_layer(registry, nl));
            upload_cloths(verletPass,
                          streamer.antourage_at_layer(registry, nl));
        }
        voxelMirror.upload_all(stack.layer(nl));
        if (mirrorVerify) voxelMirror.verify(stack.layer(nl));

        game::PlacedCell placed{};
        if (reg.valid(player)) {
            placed = game::place_body_at(reg, stack.layer(nl), player, savedPos);
            reg.emplace_or_replace<Look>(player, Look{savedLook});
            game::pult_from_look(reg, player, steer_frame_of(&stack.layer(nl).gravity()));
            const vec3& lp = reg.get<Transform>(player).pos;
            const Controller& lc = reg.get<const Controller>(player);
            std::fprintf(stderr, "[load] тело @%.2f,%.2f,%.2f, взгляд yaw %.3f pitch %.3f\n",
                         static_cast<double>(lp.x), static_cast<double>(lp.y),
                         static_cast<double>(lp.z), static_cast<double>(lc.yaw),
                         static_cast<double>(lc.pitch));
        }
        if (!placed.ok) {
            std::snprintf(saveLine, sizeof(saveLine),
                          "загружено, этаж %d; размещение не удалось%s",
                          currentFloor,
                          arrivedRestored ? " (этаж восстановлен)" : "");
        } else {
            std::snprintf(saveLine, sizeof(saveLine),
                          "загружено: этаж %d @%u,%u,%u, %d руб. на счёте, %u живых",
                          currentFloor, static_cast<unsigned>(scx),
                          static_cast<unsigned>(scy),
                          static_cast<unsigned>(scz),
                          camera_account(),
                          static_cast<unsigned>(pool.alive()));
        }
        saveLineAt = simTick;
        std::fprintf(stderr, "[load] %s; тик %llu, вахта %llu, фаза света %d; "
                             "экземпляров предметов %zu из %u; желаний %zu (заказчик жив у %zu)\n",
                     saveLine, static_cast<unsigned long long>(simTick),
                     static_cast<unsigned long long>(watch_watch(simTick)),
                     watch_light_phase(simTick), g_itemInstances.rows.size(),
                     game::kItemInstanceCap, g_desires.rows.size(),
                     static_cast<std::size_t>(std::count_if(
                         g_desires.rows.begin(), g_desires.rows.end(),
                         [&](const game::Desire& d) { return pool.handle_valid(d.customer); })));
        giga::app::crash_log_breadcrumb("save", "load_run");
        if (shell.screen != AppScreen::Playing) menu_start_playing();
    };

    // Тела, собранные последним кадром в динамический набор прохода мешей, —
    // для строки `[mesh]` в конце съёмки (экземпляры и отобранное — в PropPass).
    std::uint32_t bodiesCollected = 0;
    while (running) {
        giga::app::crash_log_set_context(
            currentFloor, simTick, g_saveSlot,
            shotPath ? "shot"
                     : (shell.screen == AppScreen::Playing
                            ? "playing"
                            : (shell.screen == AppScreen::RunOver ? "run_over"
                                                                  : "menu")));
        if (reg.valid(player)) activeLayer = reg.get<Transform>(player).layer;
        project_god_onto_body(); // Б4: тело могло смениться с прошлого кадра
        bool propPassNeedsRebuild = false;

        const auto antourage_carve_step_here =
            [&](const std::vector<std::uint32_t>& dirty,
                std::uint32_t seed) -> bool {
            const game::AntourageBake* ab =
                streamer.antourage_at_layer(registry, activeLayer);
            if (ab == nullptr || dirty.empty()) return false;
            return game::antourage_carve_step(stack.layer(activeLayer), *ab,
                                              dirty.data(), dirty.size(),
                                              particleBursts, seed,
                                              &antourageFalling) > 0;
        };

        const auto geometry_changed =
            [&](game::GeomWriter who, LayerId layer,
                const std::vector<std::uint32_t>& cells, std::uint32_t seed,
                CarveTiming* t = nullptr) -> std::uint32_t {
            const std::size_t wi = static_cast<std::size_t>(who);
            ++g_geomStats.calls[wi];
            g_geomStats.cells[wi] += cells.size();
            if (cells.empty() || layer == kInvalidLayer) return 0;
            const bool live = layer == activeLayer;
            if (!live) ++g_geomStats.foreign[wi];
            const std::uint16_t debt = game::geom_debt(who);
            World& w = stack.layer(layer);
            std::uint32_t woken = 0;
            auto ct0 = std::chrono::steady_clock::now();
            const auto lap = [&](float CarveTiming::*slot) {
                if (t != nullptr) t->*slot += carve_ms_since(ct0);
                ct0 = std::chrono::steady_clock::now();
            };
            // Поле излучателей помнит, что светило до, — сравнение честное и
            // субвоксельное; таблица ламп перестраивается только если задето.
            if (live && (debt & game::kDebtEmitters) != 0 &&
                game::patch_emitter_field(w, g_emitterField, cells.data(),
                                          cells.size())) {
                g_bakedFloorLights = game::bake_material_lights(
                    w, g_emitterField, g_emitterClusters);
                rebuild_static_light_table(reg, layer, /*reset=*/false,
                                           nav.network(), simTick);
                nav.set_light_table(g_lampTable.lamps.data(), g_lampTable.lamps.size(),
                                    gpu::kGridCellSlots, g_staticTableGen);
            }
            if (live && game::kMatMobileEmitterAny &&
                game::geom_writes_matter(who)) {
                game::patch_mobile_emitter_field(
                    w, g_mobileEmitterField, cells.data(), cells.size());
            }
            lap(&CarveTiming::lightMatMs);
            // Зеркало платит только названные клетки.
            if (live && (debt & game::kDebtMirror) != 0)
                voxelMirror.mark_dirty(cells.data(), cells.size());
            lap(&CarveTiming::mirrorMarkMs);
            if (live && (debt & game::kDebtMedium) != 0 && mediumPass.ready())
                mediumPass.wake_cells(cells.data(), cells.size(), w,
                                      voxelMirror);
            ct0 = std::chrono::steady_clock::now();  // будильник в разбивку не входит
            if ((debt & game::kDebtDiffusion) != 0)
                mark_diffusion_dirty(diffusionDriver, w.grid(), layer, cells);
            lap(&CarveTiming::diffMs);
            // Сток допекания: O(1) на клетку патч клиренса, долг света и
            // поколение мира — всё внутри, снаружи поднимать нечего.
            if ((debt & game::kDebtRebake) != 0)
                nav.patch_carved_cells(w.grid(), cells.data(), cells.size(),
                                       simTick);
            lap(&CarveTiming::patchMs);
            if (live && (debt & game::kDebtAnchors) != 0 &&
                game::anchor_validate_step(reg, w, layer, bus, cells,
                                           &particleBursts, seed,
                                           &excretedCells) > 0)
                propPassNeedsRebuild = true;
            // Спящие тела над ушедшей опорой просыпаются: труп на плите
            // падает вместе с ней, а не висит до первого толчка.
            if (live && (debt & game::kDebtBodies) != 0)
                woken = rigid_wake_dirty_cells(reg, layer, cells.data(),
                                               cells.size());
            lap(&CarveTiming::anchorMs);
            if (live && (debt & game::kDebtAntourage) != 0 &&
                antourage_carve_step_here(cells, seed))
                propPassNeedsRebuild = true;
            lap(&CarveTiming::antrMs);
            return woken;
        };

        std::uint64_t now = SDL_GetPerformanceCounter();
        float frameDt = static_cast<float>((now - prevTicks) / freq);
        prevTicks = now;
        {
            static float wallRing[256];
            static unsigned wallHead = 0;
            if (g_wallFirstMs < 0.0f) {
                g_wallFirstMs = frameDt * 1000.0f;
            } else {
                wallRing[wallHead & 255u] = frameDt * 1000.0f;
                ++wallHead;
            }
            g_wallRing = wallRing;
            g_wallSeen = wallHead;
        }

        {
            static const float hitchMs = [] {
                const char* e = std::getenv("GIGA_HITCH_MS");
                return e != nullptr ? static_cast<float>(std::atof(e)) : 50.0f;
            }();
            const float wallMs = frameDt * 1000.0f;
            if (wallMs > hitchMs && g_wallSeen > 1) {
                const auto& gt = renderer.timer;
                std::fprintf(
                    stderr,
                    "[hitch] frame %.0f ms | cpu sim %.1f render %.1f "
                    "other %.1f | carve %.2f, light_swap %.2f, "
                    "prop_skin %.2f, entry %d | gpu peak %.1f ms: lgrid %.1f, "
                    "vflush %.1f, cull %.1f, simphys %.1f, world %.1f, "
                    "bodies %.1f, props %.1f, drawphys %.1f, hud %.1f "
                    "(dropped %u)\n",
                    static_cast<double>(wallMs),
                    static_cast<double>(g_frameMark.simMs),
                    static_cast<double>(g_frameMark.renderMs),
                    static_cast<double>(wallMs - g_frameMark.simMs -
                                        g_frameMark.renderMs),
                    static_cast<double>(g_frameMark.carveMs),
                    static_cast<double>(g_frameMark.lightSwapMs),
                    static_cast<double>(g_frameMark.propSkinMs),
                    g_frameMark.floorEntry ? 1 : 0,
                    static_cast<double>(gt.frame_ms_max()),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::LightGrid)),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::VoxelFlush)),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::Cull)),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::SimPhysics)),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::World)),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::Bodies)),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::Props)),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::DrawPhysics)),
                    static_cast<double>(gt.pass_ms_max(gpu::GpuPass::Hud)),
                    gt.dropped());
                // Разбор — до сброса меток в блоке [prof] ниже: только здесь он принадлежит провалившемуся кадру
                if (!g_profOn) {
                    std::fprintf(stderr,
                                 "[hitch-cpu] разбор недоступен — нужен "
                                 "GIGA_PROF=1 (или --prof)\n");
                } else {
                    char cpu[768];
                    int n = 0;
                    const auto put = [&](const char* nm, float ms) {
                        if (ms < 0.1f) return;
                        const int left = static_cast<int>(sizeof cpu) - n;
                        if (left > 48)
                            n += std::snprintf(cpu + n, static_cast<size_t>(left),
                                               " %s %.1f", nm, ms);
                    };
                    // `big_judge` живёт ВНУТРИ тика (см. его объявление), и
                    // потому считается ребёнком `tick`, а не слагаемым кадра.
                    float inTick = g_profFrameMs[kProfBigJudge] +
                                   g_profFrameMs[kProfBigDebt];
                    for (unsigned s = kProfNoise; s <= kProfNeeds; ++s)
                        inTick += g_profFrameMs[s];
                    float perFrame = 0.0f;
                    for (unsigned s = kProfFocus; s <= kProfNav; ++s)
                        perFrame += g_profFrameMs[s];
                    const float named = g_profFrameMs[kProfTick] + perFrame +
                                        g_mediumApplyMs + g_frameMark.carveMs +
                                        g_frameMark.lightSwapMs +
                                        g_frameMark.propSkinMs;
                    put("tick", g_profFrameMs[kProfTick]);
                    for (unsigned s = kProfFocus; s <= kProfNav; ++s)
                        put(prof_name(s), g_profFrameMs[s]);
                    put("med_apply", g_mediumApplyMs);
                    put("carve", g_frameMark.carveMs);
                    put("light_swap", g_frameMark.lightSwapMs);
                    put("prop_skin", g_frameMark.propSkinMs);
                    std::fprintf(stderr,
                                 "[hitch-cpu] окон %u | sim %.1f =%s | НЕ "
                                 "НАЗВАНО %.1f\n",
                                 g_profSpans,
                                 static_cast<double>(g_frameMark.simMs),
                                 n > 0 ? cpu : " —",
                                 static_cast<double>(g_frameMark.simMs - named));
                    n = 0;
                    put("big_judge", g_profFrameMs[kProfBigJudge]);
                    put("big_debt", g_profFrameMs[kProfBigDebt]);
                    for (unsigned s = kProfNoise; s <= kProfNeeds; ++s)
                        put(prof_name(s), g_profFrameMs[s]);
                    std::fprintf(stderr,
                                 "[hitch-cpu]   в тике %.1f =%s | прочее тика "
                                 "%.1f\n",
                                 static_cast<double>(g_profFrameMs[kProfTick]),
                                 n > 0 ? cpu : " —",
                                 static_cast<double>(g_profFrameMs[kProfTick] -
                                                     inTick));
                    const giga::BigJudgeCounters bj = giga::big_judge_counters();
                    std::fprintf(
                        stderr,
                        "[hitch-cpu]   суд: тиков %llu, дел взято %llu "
                        "(открыто %llu), узлов флуда %llu при бюджете "
                        "%u/тик\n",
                        static_cast<unsigned long long>(bj.steps - g_bjBase.steps),
                        static_cast<unsigned long long>(bj.cases - g_bjBase.cases),
                        static_cast<unsigned long long>(bj.opens - g_bjBase.opens),
                        static_cast<unsigned long long>(bj.floodNodes -
                                                        g_bjBase.floodNodes),
                        giga::big_judge_flood_budget());
                }
            }
            if (g_profOn && g_wallSeen > 1) {
                static giga::prof::Ring profWall, profSim, profRender,
                    profCarve, profLightSwap, profPropSkin, profMedApply,
                    profMedRec, profMedLoop, profMedFrontier, profMedCarried;
                profMedLoop.push(mediumPass.apply_loop_ms());
                profMedFrontier.push(mediumPass.apply_frontier_ms());
                {
                    static std::uint32_t lastApplySeq = 0;
                    if (mediumPass.apply_seq() != lastApplySeq) {
                        lastApplySeq = mediumPass.apply_seq();
                        profMedCarried.push(
                            static_cast<float>(mediumPass.apply_carried()));
                    }
                }
                profWall.push(wallMs);
                profSim.push(g_frameMark.simMs);
                profRender.push(g_frameMark.renderMs);
                profCarve.push(g_frameMark.carveMs);
                profLightSwap.push(g_frameMark.lightSwapMs);
                profPropSkin.push(g_frameMark.propSkinMs);
                profMedApply.push(g_mediumApplyMs);
                profMedRec.push(g_mediumRecMs);
                for (unsigned s = 0; s < kProfCount; ++s) {
                    g_profRing[s].push(g_profFrameMs[s]);
                    g_profFrameMs[s] = 0.0f;
                }
                g_profSpans = 0;  // сторож однокадровости — рядом со сбросом сумм
                g_bjBase = giga::big_judge_counters();  // база разности суда
                static unsigned profFrames = 0;
                if ((++profFrames & 255u) == 0u) {
                    const giga::prof::Stats w = giga::prof::ring_stats(profWall);
                    std::fprintf(stderr,
                                 "[prof] ===== %u кадров | wall med %.2f p90 "
                                 "%.2f peak %.2f мс | medium live %u quanta %u "
                                 "| bodies %u =====\n",
                                 profFrames, static_cast<double>(w.median),
                                 static_cast<double>(w.p90),
                                 static_cast<double>(w.peak),
                                 mediumPass.live_count(),
                                 mediumPass.live_quanta(),
                                 propPass.dynamic_count());
                    const auto line = [](const char* name,
                                         const giga::prof::Ring& r) {
                        const giga::prof::Stats st = giga::prof::ring_stats(r);
                        std::fprintf(stderr,
                                     "[prof] %-11s med %8.3f  p90 %8.3f  peak "
                                     "%8.3f\n",
                                     name, static_cast<double>(st.median),
                                     static_cast<double>(st.p90),
                                     static_cast<double>(st.peak));
                    };
                    line("sim", profSim);
                    line("render", profRender);
                    for (unsigned s = 0; s < kProfCount; ++s)
                        line(prof_name(s), g_profRing[s]);
                    line("carve", profCarve);
                    line("light_swap", profLightSwap);
                    line("prop_skin", profPropSkin);
                    line("med_apply", profMedApply);
                    line("med_record", profMedRec);
                    line("med_loop", profMedLoop);
                    line("med_frontier", profMedFrontier);
                    line("med_carried", profMedCarried);
                    // Состав окна последнего применения: cmp-only = чистая
                    // цена memcmp неизменённых, copied = memcpy+recount.
                    std::fprintf(stderr,
                                 "[prof] med-apply-mix window %u carried %u "
                                 "cmp-only %u copied %u lazy %u skip-fresh "
                                 "%u\n",
                                 mediumPass.apply_window(),
                                 mediumPass.apply_carried(),
                                 mediumPass.apply_cmp_only(),
                                 mediumPass.apply_copied(),
                                 mediumPass.apply_lazy(),
                                 mediumPass.apply_skip_fresh());
                    {
                        const BigCourtStatus bj = big_judge_status();
                        std::fprintf(stderr,
                                     "[prof] big-judge pending %u phase %u "
                                     "case %u conv-left %u | loose %u "
                                     "supported %u retries %u\n",
                                     bj.pending, bj.phase, bj.caseNodes,
                                     bj.convertLeft, bj.verdictsLoose,
                                     bj.verdictsSupported, bj.retries);
                    }
                    if (const RigidStats* rs = reg.ctx().find<RigidStats>())
                        std::fprintf(stderr,
                                     "[prof] rigid-stats bodies %u awake %u "
                                     "agents %u links %u | noisy %u "
                                     "(лин %u вращ %u maxV %.3f) "
                                     "quiet-no-touch %u | будят: линк %u "
                                     "пара %u агент %u извне %u | суставы выше "
                                     "порога %u maxC %.4f м решений %u | "
                                     "ПУЗЫРЬ: цепей %u в пузыре %u застыло %u "
                                     "| не застыло: шумных %u одиночек %u в "
                                     "руках %u | ожило: пузырь %u извне %u "
                                     "агент %u пара %u сустав %u руки %u | "
                                     "bins %.3f ms presence %.3f ms "
                                     "solve %.3f ms (последний тик) | "
                                     "medium-wakes %llu (всего)\n",
                                     rs->bodies, rs->awake, rs->agents,
                                     rs->links, rs->noisyBodies,
                                     rs->noisyLinear, rs->noisySpin,
                                     static_cast<double>(rs->noisyMaxV),
                                     rs->quietNoTouch, rs->wokeLink,
                                     rs->wokePair, rs->wokeAgent,
                                     rs->wokeExtern, rs->linksBeyondSlop,
                                     static_cast<double>(rs->linkMaxAbsC),
                                     rs->linksSolved,
                                     rs->chains, rs->chainsInBubble,
                                     rs->suspended, rs->notSuspendedNoisy,
                                     rs->notSuspendedLoose,
                                     rs->notSuspendedCarried,
                                     rs->unsuspBubble, rs->unsuspExtern,
                                     rs->unsuspAgent, rs->unsuspPair,
                                     rs->unsuspLink, rs->unsuspCarry,
                                     static_cast<double>(rs->binsMs),
                                     static_cast<double>(rs->presenceMs),
                                     static_cast<double>(rs->solveMs),
                                     static_cast<unsigned long long>(
                                         g_profMediumRigidWakes));
                    if (renderer.timer.supported()) {
                        const auto& gt = renderer.timer;
                        std::fprintf(
                            stderr,
                            "[prof] gpu lgrid %.2f vflush %.2f cull %.2f "
                            "simphys %.2f world %.2f bodies %.2f props %.2f "
                            "drawphys %.2f hud %.2f light %.2f raster %.2f medium %.2f | "
                            "frame %.2f peak %.2f (dropped %u)\n",
                            static_cast<double>(
                                gt.pass_ms(gpu::GpuPass::LightGrid)),
                            static_cast<double>(
                                gt.pass_ms(gpu::GpuPass::VoxelFlush)),
                            static_cast<double>(gt.pass_ms(gpu::GpuPass::Cull)),
                            static_cast<double>(
                                gt.pass_ms(gpu::GpuPass::SimPhysics)),
                            static_cast<double>(gt.pass_ms(gpu::GpuPass::World)),
                            static_cast<double>(
                                gt.pass_ms(gpu::GpuPass::Bodies)),
                            static_cast<double>(gt.pass_ms(gpu::GpuPass::Props)),
                            static_cast<double>(
                                gt.pass_ms(gpu::GpuPass::DrawPhysics)),
                            static_cast<double>(gt.pass_ms(gpu::GpuPass::Hud)),
                            static_cast<double>(gt.pass_ms(gpu::GpuPass::Light)),
                            static_cast<double>(
                                gt.pass_ms(gpu::GpuPass::Raster)),
                            static_cast<double>(gt.pass_ms(gpu::GpuPass::Medium)),
                            static_cast<double>(gt.frame_ms()),
                            static_cast<double>(gt.frame_ms_max()),
                            gt.dropped());
                    }
                }
            }
            {
                static auto soakT0 = std::chrono::steady_clock::now();
                static auto soakLast = soakT0;
                static giga::prof::Ring soakFrame;
                static unsigned soakFrames = 0, soakHitches = 0;
                static float soakWorst = 0.0f;
                static bool soakHeader = false;

                if (!soakHeader) {
                    soakHeader = true;
                    int sw = 0, sh = 0;
                    SDL_GetWindowSizeInPixels(window, &sw, &sh);
                    soak_log("\n[soak] ===== НОВЫЙ ПРОГОН | сборка %s %s (%s) "
                             "| окно %dx%d =====\n",
                             __DATE__, __TIME__, kBuildKind, sw, sh);
                }

                soakFrame.push(wallMs);
                ++soakFrames;
                if (wallMs > soakWorst) soakWorst = wallMs;

                {
                    static vec3 stuckLastPos{0, 0, 0};
                    static double stuckSince = 0.0;
                    static bool stuckArmed = false;
                    static double stuckLastReport = -1e9;
                    const double nowSec =
                        std::chrono::duration<double>(
                            std::chrono::steady_clock::now() - soakT0)
                            .count();
                    if (reg.valid(player)) {
                        const vec3 p = reg.get<Transform>(player).pos;
                        const Controller* ctl = reg.try_get<Controller>(player);
                        const float wish =
                            ctl != nullptr
                                ? std::fabs(ctl->wishDir.x) +
                                      std::fabs(ctl->wishDir.y) +
                                      std::fabs(ctl->wishDir.z)
                                : 0.0f;
                        const vec3 d = p - stuckLastPos;
                        const float moved =
                            std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                        if (wish > 0.1f && moved < 0.05f) {
                            if (!stuckArmed) { stuckArmed = true; stuckSince = nowSec; }
                        } else {
                            stuckArmed = false;
                        }
                        if (stuckArmed && nowSec - stuckSince > 1.0 &&
                            nowSec - stuckLastReport > 3.0) {
                            stuckLastReport = nowSec;
                            const World& w = stack.layer(activeLayer);
                            const int cx = static_cast<int>(p.x / kCellSize);
                            const int cy = static_cast<int>(p.y / kCellSize);
                            const int cz = static_cast<int>(p.z / kCellSize);
                            const vec3 g = w.gravity().at(p);
                            soak_log(
                                "[soak] EVENT stuck: %.1f с | поз %.2f %.2f %.2f "
                                "клетка %d %d %d | хочет %.2f сдвинулся %.3f м | "
                                "noclip=%d fly=%d | standable=%d | "
                                "грав %.2f %.2f %.2f | долг_шага %.1f мс | "
                                "этаж=%d слой=%u\n",
                                nowSec - stuckSince, static_cast<double>(p.x),
                                static_cast<double>(p.y), static_cast<double>(p.z),
                                cx, cy, cz, static_cast<double>(wish),
                                static_cast<double>(moved),
                                reg.all_of<NoClip>(player) ? 1 : 0,
                                ctl != nullptr && ctl->fly ? 1 : 0,
                                floor_standable(w, cx, cy, cz) ? 1 : 0,
                                static_cast<double>(g.x), static_cast<double>(g.y),
                                static_cast<double>(g.z),
                                static_cast<double>(simAccum * 1000.0f),
                                currentFloor, static_cast<unsigned>(activeLayer));
                        }
                        stuckLastPos = p;
                    }
                }

                if (g_frameMark.floorEntry) {
                    soak_log("[soak] EVENT floor-entry: кадр %.0f мс "
                             "(sim %.1f render %.1f) слой %u\n",
                             static_cast<double>(wallMs),
                             static_cast<double>(g_frameMark.simMs),
                             static_cast<double>(g_frameMark.renderMs),
                             static_cast<unsigned>(activeLayer));
                } else if (wallMs > kSoakBigFrameMs && soakFrames > 1) {
                    ++soakHitches;
                    soak_log("[soak] EVENT big-frame: %.0f мс (sim %.1f "
                             "render %.1f carve %.2f light_swap %.2f)\n",
                             static_cast<double>(wallMs),
                             static_cast<double>(g_frameMark.simMs),
                             static_cast<double>(g_frameMark.renderMs),
                             static_cast<double>(g_frameMark.carveMs),
                             static_cast<double>(g_frameMark.lightSwapMs));
                }

                const auto soakNow = std::chrono::steady_clock::now();
                const double sinceLast =
                    std::chrono::duration<double>(soakNow - soakLast).count();
                if (sinceLast >= kSoakPeriodSec && soakFrames > 1) {
                    const giga::prof::Stats fs =
                        giga::prof::ring_stats(soakFrame);
                    const RigidStats* rs = reg.ctx().find<RigidStats>();
                    const auto corpses =
                        reg.view<const game::Corpse>().size();
                    long stainPages = -1, stainUsed = -1;
                    if (const SubField<StainRGB>* sf =
                            stack.layer(activeLayer)
                                .subfields()
                                .find<StainRGB>(kStainFieldName)) {
                        stainPages = static_cast<long>(sf->page_count());
                        stainUsed = static_cast<long>(sf->pages_in_use());
                    }
                    // Клок носителя камеры: вопрос «успевает ли человек
                    // поесть» решается наклоном food/water, а не ощущением.
                    float pFood = -1.0f, pWater = -1.0f, pSleep = -1.0f;
                    int pHp = -1;
                    if (reg.valid(player))
                        if (const auto* nrs = reg.try_get<game::NpcRef>(player))
                            if (pool.valid(nrs->id)) {
                                const game::Needs& nd = pool.needs(nrs->id);
                                pFood = nd.food;
                                pWater = nd.water;
                                pSleep = nd.sleep;
                                pHp = pool.hp(nrs->id);
                            }
                    soak_log(
                        "[soak] t=%.0fс этаж=%d слой=%u | fps=%.1f кадр "
                        "med=%.1f p90=%.1f peak=%.1f мс | gpu=%.1f/%.1f | "
                        "тела=%u rigid=%u/%u линки=%u трупы=%u | "
                        "стр_зеркала=%u стр_пятен=%ld/%ld | среда=%u/%u | "
                        "толпа_мертвых=%u макро_живых=%u | "
                        "игрок hp=%d еда=%.1f вода=%.1f сон=%.1f | "
                        "длинных_кадров=%u худший=%.0f мс\n",
                        std::chrono::duration<double>(soakNow - soakT0).count(),
                        currentFloor, static_cast<unsigned>(activeLayer),
                        static_cast<double>(soakFrames) / sinceLast,
                        static_cast<double>(fs.median),
                        static_cast<double>(fs.p90),
                        static_cast<double>(fs.peak),
                        static_cast<double>(renderer.timer.frame_ms()),
                        static_cast<double>(renderer.timer.frame_ms_max()),
                        propPass.dynamic_count(),
                        rs != nullptr ? rs->bodies : 0u,
                        rs != nullptr ? rs->awake : 0u,
                        rs != nullptr ? rs->links : 0u,
                        static_cast<unsigned>(corpses),
                        voxelMirror.pages_in_pool(), stainPages, stainUsed,
                        mediumPass.live_count(), mediumPass.live_quanta(),
                        crowdDead, macroStats.living, pHp,
                        static_cast<double>(pFood), static_cast<double>(pWater),
                        static_cast<double>(pSleep), soakHitches,
                        static_cast<double>(soakWorst));
                    soakLast = soakNow;
                    soakFrames = 0;
                    soakHitches = 0;
                    soakWorst = 0.0f;
                }
            }
            g_frameMark = FrameMark{};
            g_frameT0 = std::chrono::steady_clock::now();
        }

        (void)game::deed_xp_step(reg, pool, bus);
        game::growth_step(reg, pool, bus, condView);

        // Сброс рана (U2.1 / Menu / RunOver) исполняется ТОЛЬКО здесь, до начала
        // ImGui-кадра, чтобы draw_loading_frame не вложил NewFrame() в открытый кадр.
        if (newRunWanted) {
            const bool wipe = newRunWipeSlot;
            const bool enter = newRunEnterPlaying;
            const bool retarget = newRunRetargetIntro;
            newRunWanted = false;
            newRunWipeSlot = false;
            newRunEnterPlaying = false;
            newRunRetargetIntro = false;
            reset_to_new_run(wipe, enter);
            if (retarget) {
                int rw = 0, rh = 0;
                SDL_GetWindowSizeInPixels(window, &rw, &rh);
                if (rw > 0 && rh > 0)
                    introFx.retarget_title(static_cast<float>(rw),
                                           static_cast<float>(rh));
            }
        }
        if (saveWanted && liftRide == LiftRide::Idle) {
            saveWanted = false;
            if (save_run_now())
                std::snprintf(saveLine, sizeof(saveLine),
                              "сохранено: этаж %d, %d руб. на счёте", currentFloor,
                              camera_account());
            else {
                char runPath[1024];
                run_save_path(runPath, sizeof runPath);
                std::snprintf(saveLine, sizeof(saveLine),
                              "ОШИБКА СОХРАНЕНИЯ: не удалось записать %s", runPath);
            }
            saveLineAt = simTick;
            std::fprintf(stderr, "[save] %s; тик %llu, вахта %llu, фаза света %d; "
                                 "экземпляров предметов %zu из %u; желаний %zu\n",
                         saveLine, static_cast<unsigned long long>(simTick),
                         static_cast<unsigned long long>(watch_watch(simTick)),
                         watch_light_phase(simTick), g_itemInstances.rows.size(),
                         game::kItemInstanceCap, g_desires.rows.size());
            if (const Controller* pc =
                    reg.valid(player) ? reg.try_get<const Controller>(player) : nullptr)
                std::fprintf(stderr, "[save] тело @%.2f,%.2f,%.2f, взгляд yaw %.3f pitch %.3f\n",
                             static_cast<double>(runState.player.pos.x),
                             static_cast<double>(runState.player.pos.y),
                             static_cast<double>(runState.player.pos.z),
                             static_cast<double>(std::remainder(pc->yaw, 6.2831853f)),
                             static_cast<double>(pc->pitch));
        } else if (saveWanted && liftRide != LiftRide::Idle) {
            saveWanted = false;
            std::snprintf(deedNote, sizeof(deedNote), "Подождите окончания поездки на лифте");
            deedNoteAt = simTick;
        }
        if (loadWanted) {
            perform_load_run();
        }
        if (pauseMenuReturnWanted && liftRide == LiftRide::Idle) {
            pauseMenuReturnWanted = false;
            if (!autoStand && !shotPath && reg.valid(player) &&
                reg.all_of<Controller>(player))
                (void)save_run_now(giga::app::AutosaveReason::CleanExit);
            newRunWanted = true;
            newRunWipeSlot = false;
            newRunEnterPlaying = false;
            newRunRetargetIntro = true;
        }
        if (runStartAutosaveWanted && liftRide == LiftRide::Idle &&
            shell.playing() && reg.valid(player) &&
            reg.all_of<Controller>(player)) {
            runStartAutosaveWanted = false;
            (void)save_run_now(giga::app::AutosaveReason::RunStart);
        }
        if (samosborAutosaveWanted && liftRide == LiftRide::Idle &&
            shell.playing() && reg.valid(player) &&
            reg.all_of<Controller>(player)) {
            samosborAutosaveWanted = false;
            (void)save_run_now(giga::app::AutosaveReason::SamosborEnd);
        }

        // Переход — здесь, в начале кадра, а не в колбэке консоли: посреди отрисовки слой и камера заданы
        if (pendingTeleport != game::ConsoleContext::kNoRequest) {
            const int dst = pendingTeleport;
            const int hub = pendingLandHub;
            pendingTeleport = game::ConsoleContext::kNoRequest;
            pendingLandHub = -1;
            // Пока едет лифт, переход молча гасится: второй переход посреди поездки — гонка за слой
            if (liftRide == LiftRide::Idle) do_ride(dst, hub);
            if (shotPath && reg.valid(player)) {
                if (hasCustomPos) reg.get<Transform>(player).pos = customPos;
                if (hasCustomAng) {
                    auto& cam = reg.get<Controller>(player);
                    cam.yaw = customYaw;
                    cam.pitch = customPitch;
                }
            }
        }
        if (consoleCtx.propsChanged) {
            consoleCtx.propsChanged = false;
            propPassNeedsRebuild = true;
        }
        {
            const auto profWitnessT0 = prof_now();
            const bool swapBusy = (liftRide == LiftRide::SwapRefresh ||
                                   liftRide == LiftRide::SwapDoorsNav ||
                                   liftRide == LiftRide::SwapUpload);
            const World& witnessWorld = stack.layer(activeLayer);
            const game::WitnessTick wt =
                swapBusy
                    ? game::WitnessTick{}
                    : game::witness_step(
                          reg, pool, factionRel, bus, floorRooms, chron,
                          witnessWorld, activeLayer,
                          static_cast<std::int16_t>(currentFloor), simTick,
                          &nav.sound_field(),
                          witnessWorld.subfields().find<CellType>(
                              kSubMaterialName));
            prof_add(kProfWitness, profWitnessT0);
            relTick = {};
            relTick.kills = wt.witnessed;  // HUD: замеченные деяния кадра
            relTick.changes = wt.changes;
        }
        {
            static std::uint64_t busDroppedSeen = 0;
            if (bus.dropped() != busDroppedSeen) {
                busDroppedSeen = bus.dropped();
                std::fprintf(stderr,
                             "[bus] %llu events dropped since init — ring "
                             "%zu overflowed, deeds/deaths lost\n",
                             static_cast<unsigned long long>(busDroppedSeen),
                             game::EventBus::kCapacity);
            }
        }
        supplyMoved += game::supply_cells_follow(reg, activeLayer, bus);
        game::rooms_supply_step(floorRooms, bus);
        bus.clear();
        // 10 с сима: копия FloorRooms (~4 МиБ) и пересчёт — не каждый тик
        if (simTick >= supplyAuditAt) {
            supplyAuditAt = simTick + 10u * static_cast<std::uint64_t>(kSimHz);
            std::fprintf(stderr,
                         "[запас] t=%llu сверка: комнат, где события разошлись "
                         "с пересчётом, %u; переносов между комнатами %u\n",
                         static_cast<unsigned long long>(simTick),
                         game::rooms_supply_drift(floorRooms, reg, activeLayer),
                         supplyMoved);
            const game::SoundFieldStats ss =
                game::sound_field_stats_take(nav.sound_field());
            std::fprintf(stderr,
                         "[звук] t=%llu за 10 с: оценок слуха %u, %.2f мс; "
                         "Дейкстра шумов %u (из кеша %u), точек %u (из кеша %u); "
                         "лучей стен %u (%.0f вокселей на луч), из памяти %u\n",
                         static_cast<unsigned long long>(simTick), ss.evals,
                         static_cast<double>(ss.evalNs) * 1.0e-6, ss.noiseRuns,
                         ss.noiseHits, ss.pointRuns, ss.pointHits, ss.wallRays,
                         ss.wallRays ? static_cast<double>(ss.wallVoxels) / ss.wallRays : 0.0,
                         ss.wallMemoHits);
        }

        const auto profNavT0 = prof_now();
        if (nav.step(simTick)) {
            const LayerId l = reg.valid(player)
                                  ? reg.get<Transform>(player).layer
                                  : activeLayer;
            finish_floor_nav(reg, l, nav);
        }
        prof_add(kProfNav, profNavT0);
        if (liftRide == LiftRide::Prebuilding && nav.take_prebuilt()) {
            const auto tP0 = std::chrono::steady_clock::now();
            game::NpcId pid = reg.valid(player)
                                  ? reg.get<game::NpcRef>(player).id
                                  : game::kInvalidNpc;
            streamer.prebuild_finish(stack, registry, reg, pool, pid);
            liftSwapLayer = registry.layer_at(liftDst);
            std::fprintf(stderr, "[lift] take_prebuilt: finish %.0f ms\n",
                         std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - tP0)
                             .count());
            if (liftSwapLayer != kInvalidLayer) {
                liftRide = LiftRide::SwapRefresh;
            } else {
                streamer.prebuild_cancel();
                liftRide = LiftRide::Idle;
            }
        } else if (liftRide == LiftRide::SwapRefresh) {
            const auto tS = std::chrono::steady_clock::now();
            const game::RideResult ride = lift_swap(liftDst, liftHub);
            if (!ride.moved) {
                streamer.keep_only(stack, registry, reg, pool, currentFloor);
                if (liftHub >= 0 && liftHub < 4 &&
                    doors.lift[liftHub] != game::kNoPortal)
                    game::door_open(stack.layer(activeLayer),
                                    doors.list[doors.lift[liftHub]], doorDirty);
                std::fprintf(stderr,
                             "[lift] отказ поездки %d -> %d: ездок не уехал, "
                             "этаж назначения выгружен\n",
                             currentFloor, liftDst);
            }
            liftSwapLayer = arrive_head(ride, liftHub);
            std::fprintf(stderr,
                         "[lift] swap: refresh+cabin %.0f ms (moved %u)\n",
                         std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - tS)
                             .count(),
                         ride.movedTotal);
            liftRide = liftSwapLayer != kInvalidLayer ? LiftRide::SwapDoorsNav
                                                      : LiftRide::Idle;
        } else if (liftRide == LiftRide::SwapDoorsNav) {
            const auto tS = std::chrono::steady_clock::now();
            arrive_doors_nav(liftSwapLayer, /*machine=*/true);
            // Кабина назначения зарастает до готовности (двери объявлены).
            if (liftHub >= 0 && liftHub < 4 &&
                doors.lift[liftHub] != game::kNoPortal)
            {
                static std::vector<std::uint32_t> arrivalDirt;
                arrivalDirt.clear();
                game::door_close(stack.layer(liftSwapLayer),
                                 doors.list[doors.lift[liftHub]], reg,
                                 liftSwapLayer, arrivalDirt);
                geometry_changed(game::GeomWriter::Door, liftSwapLayer,
                                 arrivalDirt, 0xD00Du);
            }
            std::fprintf(stderr, "[lift] swap: doors+nav %.0f ms\n",
                         std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - tS)
                             .count());
            liftRide = LiftRide::SwapUpload;
        } else if (liftRide == LiftRide::SwapUpload) {
            const auto tS = std::chrono::steady_clock::now();
            arrive_upload(liftSwapLayer, /*chunked=*/true);
            std::fprintf(stderr, "[lift] swap: upload %.0f ms\n",
                         std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - tS)
                             .count());
            liftRide = LiftRide::WaitFresh;
        }
        // Уровень ready(), не край nav.step(): Fresh может лечь ещё в SwapUpload, и край бы потерялся
        const std::uint64_t minRideTicks = static_cast<std::uint64_t>(
            game::elevator_ride_ticks(liftFrom, liftDst));
        if (liftRide == LiftRide::WaitFresh && nav.ready() &&
            !mediumPass.wakes_pending() &&
            !voxelMirror.entry_upload_pending() &&
            simTick - liftT0 >= minRideTicks) {
            liftRide = LiftRide::Idle;
            // «Лифт приехал» — створка субвоксельно открывается.
            if (liftHub >= 0 && liftHub < 4 &&
                doors.lift[liftHub] != game::kNoPortal)
                game::door_open(stack.layer(activeLayer),
                                doors.list[doors.lift[liftHub]], doorDirty);
            std::fprintf(stderr,
                         "[lift] ride to %d: %llu ticks cabin-to-doors "
                         "(baked+woken)\n",
                         currentFloor,
                         static_cast<unsigned long long>(simTick - liftT0));
        }
        if (voxelMirror.entry_upload_pending())
            voxelMirror.upload_entry_step(stack.layer(activeLayer));
        if (rideAutosaveArmed && liftRide != LiftRide::Prebuilding &&
            (!g_floorWritePending.valid() ||
             g_floorWritePending.wait_for(std::chrono::seconds(0)) ==
                 std::future_status::ready)) {
            rideAutosaveArmed = false;
            flush_floor_write(); // мгновенно: хвост сел; отказ печатается
            const bool ok = commit_run(rideAutosaveSnap);
            if (ok) giga::app::crash_log_breadcrumb("save", "lift_arrival");
            std::fprintf(stderr,
                         "[save] ride autosave: run.sav %s (deferred, "
                         "departed floor's tail landed)\n",
                         ok ? "written" : "FAILED");
        }
        if (liftRide != LiftRide::Idle && reg.valid(player) && liftHub >= 0) {
            std::uint8_t ccx = 0, ccy = 0;
            game::fast_hub_cell(liftHub, ccx, ccy);
            auto& ltr = reg.get<Transform>(player);
            ltr.pos.x = (static_cast<float>(ccx) + 0.5f) * kCellSize;
            ltr.pos.y = (static_cast<float>(ccy) + 0.5f) * kCellSize;
        }
        if (reg.valid(player) && activeLayer != kInvalidLayer) {
            const auto& camF = reg.get<Controller>(player);
            const vec3 aimF = camera_forward(
                camF.yaw, camF.pitch,
                steer_frame_of(&stack.layer(reg.get<Transform>(player).layer).gravity()));
            vec3 eyeF = reg.get<Transform>(player).pos;
            float reachF = game::body_reach(0); // 0 → медианный рост
            if (const auto* nrF = reg.try_get<game::NpcRef>(player))
                if (pool.valid(nrF->id)) {
                    eyeF.z += game::body_eye_height(pool.height_mm(nrF->id));
                    reachF = game::body_reach(pool.height_mm(nrF->id));
                }
            const auto profFocusT0 = prof_now();
            g_focus = game::focus_pick(reg, stack.layer(activeLayer),
                                       activeLayer, eyeF, aimF, reachF, doors,
                                       player);
            prof_add(kProfFocus, profFocusT0);
            static const bool kFocusDbg =
                std::getenv("GIGA_FOCUS_DBG") != nullptr;
            static std::uint64_t focusSaid = 0;
            if (kFocusDbg && simTick - focusSaid > kSimHz) {
                focusSaid = simTick;
                game::FocusDebug fd{};
                game::focus_pick_debug(reg, stack.layer(activeLayer),
                                       activeLayer, eyeF, aimF, reachF, doors,
                                       fd, player);
                std::fprintf(stderr,
                             "[focus] eye(%.1f,%.1f,%.1f) aim(%.2f,%.2f,%.2f)"
                             " | ents %u (в reach %u, в конусе %u, видимых %u)"
                             " | portals %u (в reach %u, в конусе %u, видимых"
                             " %u) -> what=%d dist=%.2f | ближ ent %.1f м"
                             " (%.1f,%.1f,%.1f), ближ door %.1f м"
                             " (%.1f,%.1f,%.1f)\n",
                             eyeF.x, eyeF.y, eyeF.z, aimF.x, aimF.y, aimF.z,
                             fd.entTotal, fd.entReach, fd.entCone, fd.entSeen,
                             fd.portTotal, fd.portReach, fd.portCone,
                             fd.portSeen, static_cast<int>(g_focus.what),
                             g_focus.dist, fd.nearEntDist, fd.nearEntPos.x,
                             fd.nearEntPos.y, fd.nearEntPos.z, fd.nearPortDist,
                             fd.nearPortPos.x, fd.nearPortPos.y,
                             fd.nearPortPos.z);
            }
        } else {
            g_focus = game::Focus{};
        }
        if (frameDt > 0.1f) frameDt = 0.1f; // clamp after a stall

        refresh_console_ctx();
        {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            hud.process_event(e);
            if (e.type == SDL_EVENT_QUIT) running = false;
            if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
                e.type == SDL_EVENT_WINDOW_MINIMIZED ||
                e.type == SDL_EVENT_WINDOW_HIDDEN) {
                attackHeld = false;
                rmbHeld = false;
            }
            if (shell.screen == AppScreen::Intro &&
                (e.type == SDL_EVENT_KEY_DOWN ||
                 e.type == SDL_EVENT_MOUSE_BUTTON_DOWN)) {
                // Заставка ждёт ЛЮБОЙ ввод и уходит в меню ([ui_shell.h]).
                // Клетки логотипа не пропадают — перетекают в титул меню.
                shell.screen = AppScreen::Menu;
                shell.menuPage = 0;
                introFx.retarget_title(ImGui::GetIO().DisplaySize.x,
                                       ImGui::GetIO().DisplaySize.y);
                continue;
            }
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                if (rebindCapture >= 0) {
                    if (e.key.scancode != SDL_SCANCODE_ESCAPE)
                        binds.rebind(binds.at(static_cast<std::size_t>(rebindCapture)).action,
                                     static_cast<std::uint16_t>(e.key.scancode));
                    rebindCapture = -1;
                    save_binds();
                    input.set_move_binds(game::keybind_move_binds(binds));
                } else {
                    // showConsole, а не только WantTextInput: фокус слетает с поля после Enter, и набор дёргал бы бинды
                    const bool typing = showConsole ||
                                        ImGui::GetIO().WantTextInput ||
                                        shell.window != UiWindow::None;
                    const game::KeyBind* kb = binds.find_scancode(
                        static_cast<std::uint16_t>(e.key.scancode));
                    if (kb &&
                        (shell.playing() ||
                         ((shell.screen == AppScreen::Pause ||
                           shell.screen == AppScreen::RunOver) &&
                          (kb->flags & game::kBindAlways))) &&
                        (!typing ||
                         ((kb->flags & game::kBindTyping) &&
                          (!showConsole ||
                           std::strcmp(kb->action, "console") == 0))))
                        exec_command(kb->command);
                }
            }
            // While the pause menu is up, ignore all look/move input: ImGui owns
            // the cursor and the game is frozen.
            if (shell.playing()) {
                // Клик по открытой сетке — выбор клетки, не замах: пока
                // инвентарь владеет курсором, мышь до боя не доходит.
                if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                    e.button.button == SDL_BUTTON_LEFT &&
                    shell.window == UiWindow::None) {
                    attackHeld = true;
                } else if (e.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                           e.button.button == SDL_BUTTON_LEFT) {
                    attackHeld = false;
                }
                // ПКМ = вторая РУКА (two-hands.md): тот же гейт по окну,
                // что у ЛКМ — клик по сетке до боя не доходит.
                if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                    e.button.button == SDL_BUTTON_RIGHT &&
                    shell.window == UiWindow::None) {
                    rmbHeld = true;
                } else if (e.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                           e.button.button == SDL_BUTTON_RIGHT) {
                    rmbHeld = false;
                }
                if (input.mouselook() || !ImGui::GetIO().WantCaptureMouse)
                    input.handle_event(e);
            }
        }
        }

        if (execScript != nullptr && *execScript && shell.playing() &&
            reg.valid(player) && simTick >= execResumeTick) {
            char line[256];
            std::size_t n = 0;
            bool blank = true;
            while (*execScript && *execScript != ';') {
                if (*execScript != ' ' && *execScript != '\t') blank = false;
                if (!blank && n + 1 < sizeof line) line[n++] = *execScript;
                ++execScript;
            }
            if (*execScript == ';') ++execScript;
            line[n] = '\0';
            if (!blank) {
                char msg[256];
                console.exec(consoleCtx, line, msg, sizeof msg);
                consoleLog.push_back(std::string("> ") + line);
                if (msg[0]) consoleLog.push_back(msg);
                execResumeTick = simTick + consoleCtx.waitTicks;
            }
        }
        consoleCtx.waitTicks = 0;
        if (consoleCtx.useItem != game::kInvalidItem) {
            useItemWanted = consoleCtx.useItem;
            consoleCtx.useItem = game::kInvalidItem;
        }
        if (consoleCtx.convAnswer >= 0) {
            convAnswerWanted = consoleCtx.convAnswer;
            consoleCtx.convAnswer = -1;
        }

        {
            using game::ConsoleRequest;
            const std::uint32_t reqs = consoleCtx.take_requests();
            auto has = [&](ConsoleRequest r) {
                return (reqs & game::request_bit(r)) != 0;
            };
            if (has(ConsoleRequest::Quit)) running = false;
            if (shotPath && has(ConsoleRequest::Menu)) {
                std::fprintf(stderr,
                             "[shot] пауза ОТКЛОНЕНА — измеряем, а не играем "
                             "(кадр %d)\n",
                             shotFramesSeen);
            } else if (has(ConsoleRequest::Menu) &&
                       (shell.screen == AppScreen::Playing ||
                        shell.screen == AppScreen::Pause)) {
                if (shell.playing() && showConsole) {
                    showConsole = false;
                    sync_mouse_capture(shell.window == UiWindow::None && !showBloknet);
                } else if (shell.playing() && showBloknet) {
                    showBloknet = false;
                    sync_mouse_capture(shell.window == UiWindow::None && !showConsole);
                } else if (shell.playing() && shell.window != UiWindow::None) {
                    shell.close_window();
                    sync_mouse_capture(!showConsole && !showBloknet);
                } else {
                    shell.screen = shell.screen == AppScreen::Pause
                                       ? AppScreen::Playing
                                       : AppScreen::Pause;
                    shell.menuPage = 0;
                    shell.settingsTab = nullptr;
                    if (shell.playing()) rebindCapture = -1;
                    sync_mouse_capture(shell.playing() &&
                                       shell.window == UiWindow::None &&
                                       !showConsole && !showBloknet);
                }
            }
            if (has(ConsoleRequest::Hud)) showHud = !showHud;
            if (has(ConsoleRequest::Console)) {
                showConsole = !showConsole;
                consoleFocus = showConsole;
                if (showConsole) {
                    sync_mouse_capture(false);
                } else if (shell.playing() && shell.window == UiWindow::None &&
                           !showBloknet) {
                    sync_mouse_capture(true);
                }
            }
            if (has(ConsoleRequest::Mouselook) && shell.playing()) {
                sync_mouse_capture(!input.mouselook());
            }
            if (has(ConsoleRequest::Inventory)) {
                shell.toggle(UiWindow::Inventory);
                sync_mouse_capture(shell.playing() &&
                                   shell.window == UiWindow::None &&
                                   !showConsole);
            }
            if (has(ConsoleRequest::Stereo3d)) {
                vrMode = !vrMode;
                save_ui_cfg();
                std::fprintf(stderr,
                             "[3d] Side-by-Side %s (IPD %.3f м). Это НЕ VR: "
                             "трекинга головы нет.\n",
                             vrMode ? "включено" : "выключено",
                             static_cast<double>(vrIpd));
            }
            if (has(ConsoleRequest::Fly) && shell.playing()) input.queue_fly_toggle();
            if (has(ConsoleRequest::Relief)) reliefWanted = true;
            if (has(ConsoleRequest::Save)) saveWanted = true;
            if (has(ConsoleRequest::Load)) loadWanted = true;
            if (has(ConsoleRequest::Elevator)) {
                shell.toggle(UiWindow::Elevator);
                sync_mouse_capture(shell.playing() &&
                                   shell.window == UiWindow::None &&
                                   !showConsole);
            }
            if (has(ConsoleRequest::Craft)) {
                shell.toggle(UiWindow::Craft);
                sync_mouse_capture(shell.playing() &&
                                   shell.window == UiWindow::None &&
                                   !showConsole);
            }
            if (has(ConsoleRequest::Journal)) {
                shell.toggle(UiWindow::Journal);
                sync_mouse_capture(shell.playing() &&
                                   shell.window == UiWindow::None &&
                                   !showConsole);
            }
            // Z: pull the pin. One-shot like Interact — a held key would empty the
            // bag at the weapon's own cooldown, and a grenade is not an automatic.
            if (has(ConsoleRequest::Throw)) throwWanted = true;
            if (has(ConsoleRequest::Interact)) {
                interactWanted = true;
                // Единая интеракция: дверь — такой же потребитель E, как
                // терминал/ящик (door_toggle_near no-op без проёма рядом).
                doorWanted = true;
            }
        }

        // The layer the player is currently on drives sim + render below.
        // activeLayer already defined at frame top

        if (mediumPass.ready() && activeLayer != kInvalidLayer) {
            if (mediumLayer != activeLayer) {
                mediumLayer = activeLayer;
                mediumPass.clear_live();
                big_judge_reset(); // очередь дел указывала в уехавший этаж
                mediumSubstepsDone = simTick / 4;
                {
                    World& mw = stack.layer(activeLayer);
                    const std::uint8_t* mob = medium_mobile_data(mw);
                    static std::vector<std::uint32_t> wet;
                    wet.clear();
                    const auto tAlarmScan = std::chrono::steady_clock::now();
                    if (mob)
                        for (std::uint32_t ci = 0; ci < kMacroCells; ++ci)
                            if (mob[ci] != 0u) wet.push_back(ci);
                    const double alarmScanMs =
                        std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - tAlarmScan)
                            .count();
                    if (!wet.empty()) {
                        const auto tWake = std::chrono::steady_clock::now();
                        mediumPass.wake_cells(wet.data(), wet.size(), mw,
                                              voxelMirror);
                        const double wakeMs =
                            std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - tWake)
                                .count();
                        std::fprintf(stderr,
                                     "[medium] floor alarm: %zu cells with "
                                     "medium woken on layer switch "
                                     "(скан %.1f ms, wake %.1f ms)\n",
                                     wet.size(), alarmScanMs, wakeMs);
                    }
                    {
                        static std::vector<std::uint32_t> mobileCells;
                        const auto tJudge = std::chrono::steady_clock::now();
                        collect_mobile_support_cells(mw, mobileCells);
                        const double judgeCollectMs =
                            std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - tJudge)
                                .count();
                        std::fprintf(stderr,
                                     "[judge] collect_mobile_support_cells: "
                                     "%zu клеток, %.1f ms\n",
                                     mobileCells.size(), judgeCollectMs);
                        if (!mobileCells.empty()) {
                            static CarveScratch judgeScratch;
                            static CarveResult judgeResult;
                            const std::int32_t judged = detach_judge_cells(
                                mw, mobileCells.data(), mobileCells.size(),
                                judgeScratch, judgeResult);
                            std::fprintf(stderr,
                                         "[judge] entry sweep: %zu cells, "
                                         "%d converted\n",
                                         mobileCells.size(), judged);
                            if (judged > 0) {
                                geometry_changed(game::GeomWriter::JudgeEntry,
                                                 activeLayer,
                                                 judgeResult.dirtyCells,
                                                 0x5EEDBEEFu);
                            }
                        }
                    }
                }
            }
            static std::vector<std::uint32_t> mediumMaskChanged;
            static std::vector<std::uint32_t> mediumPageChanged;
            mediumMaskChanged.clear();
            mediumPageChanged.clear();
            mediumMaskChanged.swap(seamSyncMasks);
            mediumPageChanged.swap(seamSyncPages);
            const auto ctMedA = std::chrono::steady_clock::now();
            if (voxelMirror.holds(stack.layer(activeLayer)) &&
                !voxelMirror.entry_upload_pending()) {
                mediumPass.apply_readback(
                    stack.layer(activeLayer), voxelMirror, &mediumMaskChanged,
                    game::kMatMobileEmitterAny ? &mediumPageChanged : nullptr,
                    g_mobileEmitterField.mat.size() == kMacroCells
                        ? g_mobileEmitterField.mat.data()
                        : nullptr);
                const std::uint64_t frozen = mediumPass.take_frozen_substeps();
                mediumSubstepsDone -= std::min(frozen, mediumSubstepsDone);
            }
            if (!mediumPageChanged.empty())
                (void)geometry_changed(game::GeomWriter::MediumMatter,
                                       activeLayer, mediumPageChanged,
                                       0x3ED1B000u);
            if (g_regrowWatch >= 2 && activeLayer != kInvalidLayer)
                regrow_check(stack.layer(activeLayer), voxelMirror, "шов",
                             simTick);
            g_mediumApplyMs = carve_ms_since(ctMedA);
            if (!mediumMaskChanged.empty()) {
                {
                    if (currentFloor != g_maskChurnFloor) {
                        mask_churn_report(g_maskChurnFloor);
                        g_maskChurnFloor = currentFloor;
                    }
                    const GravityFrame mf =
                        steer_frame_of(&stack.layer(activeLayer).gravity());
                    game::mask_churn_add(g_maskChurn, mediumMaskChanged.data(),
                                         mediumMaskChanged.size(), mf.axis,
                                         simTick);
                    game::mask_churn_bits(g_maskChurn,
                                          mediumPass.apply_bits_laid(),
                                          mediumPass.apply_bits_gone(),
                                          simTick);
                }
                g_profMediumRigidWakes += geometry_changed(
                    game::GeomWriter::Medium, activeLayer, mediumMaskChanged,
                    0x3ED1A000u);
            }

        }

        if (shell.sim_frozen()) {
            simAccum = 0.0f;
        } else {
            simAccum += frameDt;
            World& activeWorld = stack.layer(activeLayer);
            const Field<float>* danger = activeWorld.fields().find<float>("danger");
            const MacroGrid& activeGrid = activeWorld.grid();
            {
                vec3 eyes[giga::kMaxPresenceCenters];
                const std::uint32_t nEyes =
                    giga::camera_eyes(reg, eyes, giga::kMaxPresenceCenters);
                giga::presence_set_centers(eyes, nEyes);
            }
            game::lamp_levels_step(reg, activeLayer, g_lampTable,
                                   nav.network(), simTick);
            int guard = 0;
            const auto profTickT0 = prof_now();
            while (simAccum >= kSimDt && guard++ < 8) {
                const double simNow =
                    static_cast<double>(simTick) * static_cast<double>(kSimDt);
                const auto profNoiseT0 = prof_now();
                game::noise_step(noiseField,
                                 static_cast<std::uint32_t>(kSimDt * 1000.0f + 0.5f));
                game::sound_cue_step(reg, activeLayer, simTick, noiseField);
                prof_add(kProfNoise, profNoiseT0);
                game::equip_forget_step(reg, pool);
                {
                    const auto profBigT0 = prof_now();
                    static std::vector<std::uint32_t> bigDirty;
                    bigDirty.clear();
                    big_judge_step(stack.layer(activeLayer), bigDirty);
                    prof_add(kProfBigJudge, profBigT0);
                    // Отсюда и ниже — ДОЛГ ПИСАТЕЛЯ, своя строка профиля.
                    const auto profBigDebtT0 = prof_now();
                    if (!bigDirty.empty()) {
                        geometry_changed(game::GeomWriter::JudgeBig,
                                         activeLayer, bigDirty, 0x5EEDBEEFu);
                    }
                    prof_add(kProfBigDebt, profBigDebtT0);
                }
                if (game::NetworkField* nf = nav.network_mut();
                    nf != nullptr && nf->built()) {
                    game::NetworkBreach breaches[16]{};
                    const std::size_t nBreaches =
                        game::network_take_breaches(*nf, breaches, 16u);
                    int atomBudget = 128;
                    for (std::size_t bi = 0; bi < nBreaches && atomBudget > 0; ++bi) {
                        const game::NetworkBreach& b = breaches[bi];
                        if (b.breachMode !=
                                static_cast<std::uint8_t>(game::NetworkBreachMode::Leak) ||
                            b.material == kCellAir || b.material >= kMatCount ||
                            b.atomsPerSec == 0u)
                            continue;
                        int bx = 0;
                        int by = 0;
                        int bz = 0;
                        game::network_cell_coords(b.ci, bx, by, bz);
                        const vec3 cellCenter{
                            (static_cast<float>(bx) + 0.5f) * kCellSize,
                            (static_cast<float>(by) + 0.5f) * kCellSize,
                            (static_cast<float>(bz) + 0.5f) * kCellSize};
                        const int want =
                            std::min(static_cast<int>(b.atomsPerSec), atomBudget);
                        const int poured = giga::pour_matter(
                            activeWorld, cellCenter, b.material, want, excretedCells);
                        if (poured > 0) atomBudget -= poured;
                    }
                }
                if (showConsole || shell.window != UiWindow::None) {
                    if (reg.valid(player))
                        if (auto* c = reg.try_get<Controller>(player))
                            c->wishDir = vec3{0, 0, 0};
                } else {
                    input.apply(reg, kSimDt);
                }
                if (shotPath &&
                    (shotAction == "wall" || shotAction == "rpgcmbt") &&
                    reg.valid(player) &&
                    shotFramesSeen >= 30 && nav.ready()) {
                    const Transform& ptr = reg.get<Transform>(player);
                    const MacroGrid& g = stack.layer(activeLayer).grid();
                    const float cx = ptr.pos.x;
                    const float cy = ptr.pos.y;
                    const float cz = ptr.pos.z;
                    const float eyeZ = cz + 0.7f;
                    float bestD2 = 1.0e12f;
                    float bestDx = 0.0f, bestDy = 0.0f;
                    // Wider ring than melee reach so open-room spawns still
                    // find a wall; walk closes the gap (game::kWalkSpeedMps).
                    for (int pass = 0; pass < 2 && bestD2 >= 1.0e12f; ++pass) {
                        const float sampleZ =
                            pass == 0 ? eyeZ : (eyeZ - kCellSize);
                        const int gz =
                            static_cast<int>(sampleZ / kCellSize);
                        if (gz < 0 || gz >= kMacroDim) continue;
                        for (int ox = -8; ox <= 8; ++ox) {
                            for (int oy = -8; oy <= 8; ++oy) {
                                if (ox == 0 && oy == 0) continue;
                                const float px =
                                    cx + static_cast<float>(ox) * kCellSize;
                                const float py =
                                    cy + static_cast<float>(oy) * kCellSize;
                                const int gx = wrap_macro(
                                    static_cast<int>(px / kCellSize));
                                const int gy = wrap_macro(
                                    static_cast<int>(py / kCellSize));
                                if (g.cell(gx, gy, wrap_macro(gz)) ==
                                    kCellAir)
                                    continue;
                                const float dx =
                                    wrap_delta_f(cx, px, kWorldExtent);
                                const float dy =
                                    wrap_delta_f(cy, py, kWorldExtent);
                                const float d2 = dx * dx + dy * dy;
                                if (d2 < bestD2) {
                                    bestD2 = d2;
                                    bestDx = dx;
                                    bestDy = dy;
                                }
                            }
                        }
                    }
                    if (bestD2 < 1.0e12f) {
                        auto& cam = reg.get<Controller>(player);
                        // camera_forward / walk fwd: yaw=atan2(dy,dx) (Z-up).
                        cam.yaw = std::atan2(bestDy, bestDx);
                        cam.pitch = 0.0f;
                        if (auto* ctl = reg.try_get<Controller>(player)) {
                            ctl->fly = false;
                            // Always walk forward while out of unarmed reach
                            // (~1.9 m). wishDir.x is camera-local forward.
                            if (bestD2 > 1.2f * 1.2f)
                                ctl->wishDir = {1.0f, 0.0f, 0.0f};
                        }
                    }
                }
                if (shotPath && shotAction == "corp" && reg.valid(player) &&
                    shotFramesSeen >= 30) {
                    const vec3 ppos = reg.get<Transform>(player).pos;
                    Entity corpseEnt = entt::null;
                    for (auto cEnt :
                         reg.view<const game::Corpse, const Transform>()) {
                        if (reg.get<const Transform>(cEnt).layer !=
                            activeLayer)
                            continue;
                        if (wrap_dist2(ppos,
                                       reg.get<const Transform>(cEnt).pos,
                                       kWorldExtent) < 2.2f * 2.2f) {
                            corpseEnt = cEnt;
                            break;
                        }
                    }
                    if (corpseEnt != entt::null) {
                        // Труп рядом: НАВЕСТИСЬ (ветка E — по прицелу; Z-up:
                        // yaw=atan2(dy,dx), pitch вниз к телу под ногами).
                        auto& ccam = reg.get<Controller>(player);
                        const vec3& cps =
                            reg.get<const Transform>(corpseEnt).pos;
                        const float cdx =
                            wrap_delta_f(ppos.x, cps.x, kWorldExtent);
                        const float cdy =
                            wrap_delta_f(ppos.y, cps.y, kWorldExtent);
                        const float cdz =
                            wrap_delta_f(ppos.z, cps.z, kWorldExtent) -
                            game::body_eye_height(pool.height_mm(
                                reg.get<game::NpcRef>(player).id));
                        ccam.yaw = std::atan2(cdy, cdx);
                        ccam.pitch = std::atan2(
                            cdz, std::sqrt(cdx * cdx + cdy * cdy));
                        if (auto* ctl = reg.try_get<Controller>(player)) {
                            ctl->wishDir = vec3{0.0f, 0.0f, 0.0f};
                        }
                    } else {
                        Entity bestMob = entt::null;
                        float bestD2 = 1.0e12f;
                        vec3 bestPos{};
                        for (auto me : reg.view<const game::MobRef,
                                                const Transform>()) {
                            if (reg.all_of<game::Dead>(me)) continue;
                            const Transform& tr =
                                reg.get<const Transform>(me);
                            if (tr.layer != activeLayer) continue;
                            const float d2 =
                                wrap_dist2(ppos, tr.pos, kWorldExtent);
                            if (d2 < bestD2) {
                                bestD2 = d2;
                                bestMob = me;
                                bestPos = tr.pos;
                            }
                        }
                        if (bestMob != entt::null) {
                            auto& cam = reg.get<Controller>(player);
                            const float dx = wrap_delta_f(
                                ppos.x, bestPos.x, kWorldExtent);
                            const float dy = wrap_delta_f(
                                ppos.y, bestPos.y, kWorldExtent);
                            cam.yaw = std::atan2(dy, dx);
                            cam.pitch = -0.15f;
                            if (auto* ctl =
                                    reg.try_get<Controller>(player)) {
                                ctl->fly = false;
                                if (bestD2 > 1.5f * 1.5f)
                                    ctl->wishDir = {1.0f, 0.0f, 0.0f};
                            }
                        }
                    }
                }
                // Embodied crowd (#12): needs decay, then the utility brain

                const auto profDiffT0 = prof_now();
                game::ai_panic_publish_step(reg, pool, diffusionDriver,
                                            activeWorld, activeLayer, kSimDt);
                diffusion_tick(diffusionDriver, activeWorld, activeLayer, simTick);
                prof_add(kProfDiffusion, profDiffT0);
                danger = activeWorld.fields().find<float>("danger");
                const bool steerProbeOn =
                    (shotAction == "vedenie" && shotFramesSeen >= 450);
                if (shotAction == "zrenie" && shotFramesSeen >= 450 &&
                    (simTick % game::kWanderPeriod) == 0) {
                    game::sight_probe_pass(
                        reg, activeGrid, noiseField, activeLayer,
                        steer_frame_of(&activeWorld.gravity()), sightProbe,
                        &nav.sound_field(),
                        activeWorld.subfields().find<CellType>(kSubMaterialName));
                    if (sightProbe.passes - sightProbeLastPrint >= 32) {
                        sightProbeLastPrint = sightProbe.passes;
                        const double pz = static_cast<double>(sightProbe.passes);
                        for (std::size_t i = 0; i < game::kSightWhoCount; ++i) {
                            if (sightProbe.observers[i] == 0) continue;
                            const double seen =
                                static_cast<double>(sightProbe.seen[i]);
                            std::fprintf(
                                stderr,
                                "[zrenie] floor=%d %s: тел/проход=%.1f (стоят=%.1f) "
                                "ЗАМЕЧЕНО пар/проход=%.1f | в конусе=%.1f%% "
                                "ЛУЧ ЧИСТ=%.1f%% СКВОЗЬ СТЕНУ=%.1f%% "
                                "конус И луч=%.1f%%\n",
                                currentFloor, game::kSightWhoRows[i].name,
                                static_cast<double>(sightProbe.observers[i]) / pz,
                                static_cast<double>(sightProbe.standing[i]) / pz,
                                seen / pz,
                                seen != 0.0 ? 100.0 * static_cast<double>(
                                                          sightProbe.inCone[i]) / seen
                                            : 0.0,
                                seen != 0.0 ? 100.0 * static_cast<double>(
                                                          sightProbe.clear[i]) / seen
                                            : 0.0,
                                seen != 0.0 ? 100.0 * static_cast<double>(
                                                          sightProbe.thruWall[i]) / seen
                                            : 0.0,
                                seen != 0.0 ? 100.0 * static_cast<double>(
                                                          sightProbe.coneClear[i]) / seen
                                            : 0.0);
                        }
                        std::fprintf(
                            stderr,
                            "[zrenie] ЦЕНА: отсечек=%.0f/проход (%.3f мс), "
                            "маршей=%.1f/проход (%.3f мс, %.0f нс/марш) | "
                            "человека видят пар=%.2f/проход, сквозь стену=%.2f\n",
                            static_cast<double>(sightProbe.distTests) / pz,
                            static_cast<double>(sightProbe.cheapNanos) / pz / 1e6,
                            static_cast<double>(sightProbe.rays) / pz,
                            static_cast<double>(sightProbe.rayNanos) / pz / 1e6,
                            sightProbe.rays != 0
                                ? static_cast<double>(sightProbe.rayNanos) /
                                      static_cast<double>(sightProbe.rays)
                                : 0.0,
                            static_cast<double>(sightProbe.humanSeen) / pz,
                            static_cast<double>(sightProbe.humanThruWall) / pz);
                        char bins[256];
                        {
                            int at = 0;
                            std::uint64_t all = 0;
                            for (std::size_t i = 0;
                                 i < game::SightProbe::kSightBins; ++i)
                                all += sightProbe.distHist[i];
                            for (std::size_t i = 0;
                                 i < game::SightProbe::kSightBins; ++i) {
                                if (sightProbe.distHist[i] == 0) continue;
                                at += std::snprintf(
                                    bins + at,
                                    sizeof(bins) - static_cast<std::size_t>(at),
                                    " %zum=%.0f%%", i * 4,
                                    all != 0 ? 100.0 * static_cast<double>(
                                                           sightProbe.distHist[i]) /
                                                   static_cast<double>(all)
                                             : 0.0);
                                if (at >= static_cast<int>(sizeof(bins)) - 1) break;
                            }
                            if (at == 0) std::snprintf(bins, sizeof(bins), " нет");
                        }
                        std::fprintf(
                            stderr,
                            "[zrenie] ОКНО ПОЛЯ: решётка 4м клеток=%llu "
                            "(твёрдых=%.1f%% пустых=%.1f%% СМЕШАННЫХ=%.1f%%) "
                            "ТЕЛОПРИГОДНЫХ=%llu (%.1f%%) | "
                            "дальность контактов:%s\n",
                            static_cast<unsigned long long>(sightProbe.cellsTotal),
                            sightProbe.cellsTotal != 0
                                ? 100.0 * static_cast<double>(sightProbe.cellsSolid) /
                                      static_cast<double>(sightProbe.cellsTotal)
                                : 0.0,
                            sightProbe.cellsTotal != 0
                                ? 100.0 * static_cast<double>(sightProbe.cellsAir) /
                                      static_cast<double>(sightProbe.cellsTotal)
                                : 0.0,
                            sightProbe.cellsTotal != 0
                                ? 100.0 * static_cast<double>(sightProbe.cellsMixed) /
                                      static_cast<double>(sightProbe.cellsTotal)
                                : 0.0,
                            static_cast<unsigned long long>(
                                sightProbe.cellsStandable),
                            sightProbe.cellsTotal != 0
                                ? 100.0 *
                                      static_cast<double>(sightProbe.cellsStandable) /
                                      static_cast<double>(sightProbe.cellsTotal)
                                : 0.0,
                            bins);
                        {
                            // КАРМАНЫ — размер ошибки формы «id области на
                            // макроклетку» (шапка `cell_air_pockets`).
                            std::uint64_t obsAll = 0, splitAll = 0;
                            for (std::size_t i = 0; i < game::kSightWhoCount; ++i) {
                                obsAll += sightProbe.observers[i];
                                splitAll += sightProbe.eyesSplit[i];
                            }
                            const auto pct = [](std::uint64_t a, std::uint64_t b) {
                                return b != 0 ? 100.0 * static_cast<double>(a) /
                                                    static_cast<double>(b)
                                              : 0.0;
                            };
                            const std::uint64_t* h = sightProbe.pocketHist;
                            const std::uint64_t cellsAll =
                                h[0] + h[1] + h[2] + h[3] + h[4];
                            std::fprintf(
                                stderr,
                                "[zrenie] КАРМАНЫ: клеток 128^3 по числу воздушных "
                                "карманов: 0=%.1f%% 1=%.1f%% 2=%.1f%% 3=%.1f%% "
                                "4+=%.1f%% (расщеплённых %llu) | ГЛАЗ в "
                                "расщеплённой клетке=%.3f%% (%llu из %llu; монстр "
                                "%.3f%% житель %.3f%% человек %.3f%%) | ПАР с таким "
                                "глазом=%.3f%% всех пар, и %.3f%% пар С ПЕРЕКРЫТЫМ "
                                "ЛУЧОМ\n",
                                pct(h[0], cellsAll), pct(h[1], cellsAll),
                                pct(h[2], cellsAll), pct(h[3], cellsAll),
                                pct(h[4], cellsAll),
                                static_cast<unsigned long long>(h[2] + h[3] + h[4]),
                                pct(splitAll, obsAll),
                                static_cast<unsigned long long>(splitAll),
                                static_cast<unsigned long long>(obsAll),
                                pct(sightProbe.eyesSplit[0], sightProbe.observers[0]),
                                pct(sightProbe.eyesSplit[1], sightProbe.observers[1]),
                                pct(sightProbe.eyesSplit[2], sightProbe.observers[2]),
                                pct(sightProbe.pairsSplit, sightProbe.rays),
                                pct(sightProbe.pairsSplitBlocked,
                                    sightProbe.pairsBlocked));
                        }
                        std::fprintf(
                            stderr,
                            "[zrenie] СЛУХ: спросили=%.1f/проход, услышали=%.1f "
                            "(%.1f%%), СКВОЗЬ МАТЕРИЮ=%.1f (%.1f%% услышанного), "
                            "клеток кладки на путь=%.2f, толщина=%.3f мс\n",
                            static_cast<double>(sightProbe.earsTotal) / pz,
                            static_cast<double>(sightProbe.heard) / pz,
                            sightProbe.earsTotal != 0
                                ? 100.0 * static_cast<double>(sightProbe.heard) /
                                      static_cast<double>(sightProbe.earsTotal)
                                : 0.0,
                            static_cast<double>(sightProbe.heardThruWall) / pz,
                            sightProbe.heard != 0
                                ? 100.0 *
                                      static_cast<double>(sightProbe.heardThruWall) /
                                      static_cast<double>(sightProbe.heard)
                                : 0.0,
                            sightProbe.heardThruWall != 0
                                ? static_cast<double>(sightProbe.blockersSum) /
                                      static_cast<double>(sightProbe.heardThruWall)
                                : 0.0,
                            static_cast<double>(sightProbe.thickNanos) / pz / 1e6);
                    }
                }
                if (steerProbeOn)
                    game::steer_probe_begin(reg, activeLayer,
                                            steer_frame_of(&activeWorld.gravity()),
                                            steerProbe);
                const auto profPerceiveT0 = prof_now();
                perceiveTick = game::perceive_step(
                    reg, activeGrid, noiseField, pool, game::foe_masks(factionRel), activeLayer,
                    simTick, &activeWorld.gravity(), &nav.zones(),
                    &nav.sound_field(),
                    activeWorld.subfields().find<CellType>(kSubMaterialName));
                prof_add(kProfAcoustics, profPerceiveT0);
                heardMobs = perceiveTick.heard;
                boiWindow.turned += perceiveTick.turned;
                if (shotAction == "zrenie" && shotFramesSeen >= 450) {
                    perceiveSum.bodies += perceiveTick.bodies;
                    perceiveSum.blind += perceiveTick.blind;
                    perceiveSum.scanned += perceiveTick.scanned;
                    perceiveSum.pairsNear += perceiveTick.pairsNear;
                    perceiveSum.pairsCone += perceiveTick.pairsCone;
                    perceiveSum.rays += perceiveTick.rays;
                    perceiveSum.occluded += perceiveTick.occluded;
                    perceiveSum.sawFoe += perceiveTick.sawFoe;
                    perceiveSum.heard += perceiveTick.heard;
                    perceiveSum.claimSight += perceiveTick.claimSight;
                    perceiveSum.claimNoise += perceiveTick.claimNoise;
                    if (++perceiveSumTicks % 250 == 0)
                        std::fprintf(
                            stderr,
                            "[vospriyatie] floor=%d окно=%llu тиков: посещено "
                            "%.1f тел/тик (слепых %.2f) | ПЕРЕБРАНО=%.0f "
                            "кандидатов/тик | пар в радиусе=%.1f "
                            "из них в конусе=%.1f (%.1f%%) | маршей=%.1f "
                            "ЗАСЛОНЕНО=%.1f (%.1f%% маршей ОТКЛОНЕНО) | "
                            "увидели врага=%.2f, услышали=%.2f, заявок "
                            "зрения=%.2f слуха=%.2f\n",
                            currentFloor,
                            static_cast<unsigned long long>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.bodies) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.blind) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.scanned) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.pairsNear) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.pairsCone) /
                                static_cast<double>(perceiveSumTicks),
                            perceiveSum.pairsNear != 0
                                ? 100.0 * static_cast<double>(perceiveSum.pairsCone) /
                                      static_cast<double>(perceiveSum.pairsNear)
                                : 0.0,
                            static_cast<double>(perceiveSum.rays) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.occluded) /
                                static_cast<double>(perceiveSumTicks),
                            perceiveSum.rays != 0
                                ? 100.0 * static_cast<double>(perceiveSum.occluded) /
                                      static_cast<double>(perceiveSum.rays)
                                : 0.0,
                            static_cast<double>(perceiveSum.sawFoe) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.heard) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.claimSight) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.claimNoise) /
                                static_cast<double>(perceiveSumTicks));
                }
                const auto profAiT0 = prof_now();
                aiTick = game::ai_step(
                    reg, pool, danger, activeGrid, activeLayer, simNow, kSimDt, aiCfg,
                    &aiMem, nullptr, &activeWorld, &bus, simTick, &nav.zones());
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Flee, steerProbe);
                game::ai_equip_step(reg, pool, activeLayer, simTick);
                prof_add(kProfAi, profAiT0);
                if (aiCfg.enabled && (lastAimemLogTick == ~0ull ||
                                     simTick - lastAimemLogTick >= 60ull)) {
                    lastAimemLogTick = simTick;
                    std::fprintf(stderr,
                                 "[errand] STEP tick=%llu seen=%u pick=%u walk=%u "
                                 "arrive=%u serve=%u unreach=%u offnav=%u idle=%u "
                                 "judged=%u bins=%u zdist=%u/%u\n",
                                 static_cast<unsigned long long>(simTick),
                                 placeTick.considered, placeTick.picked,
                                 placeTick.walking, placeTick.arrived,
                                 placeTick.serving,
                                 placeTick.unreachable, placeTick.offnav,
                                 placeTick.idle, placeTick.judged, placeTick.bins,
                                 placeTick.zoneDistSum, placeTick.zoneDistBodies);
                    std::fprintf(stderr,
                                 "[serve] STEP tick=%llu hold=%u began=%u "
                                 "applied=%u consumed=%u bag=%u broke=%u corridor=%u "
                                 "nothing=%u relief=%.1f | сон=%u еда=%u "
                                 "питьё=%u сортир=%u\n",
                                 static_cast<unsigned long long>(simTick),
                                 serveTick.holding, serveTick.began,
                                 serveTick.applied, serveTick.consumed,
                                 serveTick.bag, serveTick.broke,
                                 serveTick.corridor,
                                 serveTick.nothing,
                                 static_cast<double>(serveTick.reliefSum),
                                 serveTick.byVerb[game::kVerbSleep],
                                 serveTick.byVerb[game::kVerbEat],
                                 serveTick.byVerb[game::kVerbDrink],
                                 serveTick.byVerb[game::kVerbToilet]);
                    // ТЕ ЖЕ ИМЕНА, что у дела, и тот же такт печати: три
                    // прохода ходьбы сравниваются построчно, а не на глаз.
                    std::fprintf(stderr,
                                 "[patrol] STEP tick=%llu seen=%u walk=%u "
                                 "arrive=%u repick=%u unreach=%u offnav=%u "
                                 "idle=%u zdist=%u/%u\n",
                                 static_cast<unsigned long long>(simTick),
                                 patrolTick.considered, patrolTick.walking,
                                 patrolTick.arrived, patrolTick.repicked,
                                 patrolTick.unreachable,
                                 patrolTick.offnav, patrolTick.idle,
                                 patrolTick.zoneDistSum,
                                 patrolTick.zoneDistBodies);
                    std::fprintf(stderr,
                                 "[wander] STEP tick=%llu seen=%u walk=%u "
                                 "arrive=%u repick=%u unreach=%u offnav=%u "
                                 "stepup=%u packed=%u zdist=%u/%u\n",
                                 static_cast<unsigned long long>(simTick),
                                 wanderTick.considered, wanderTick.walking,
                                 wanderTick.arrived, wanderTick.repicked,
                                 wanderTick.unreachable, wanderTick.offnav,
                                 wanderTick.stepup, wanderTick.packed, wanderTick.zoneDistSum,
                                 wanderTick.zoneDistBodies);
                    std::fprintf(stderr,
                                 "[aimem] STEP tick=%llu layer=%u seen=%u replan=%u "
                                 "own_ai=%u own_wander=%u "
                                 "recall=%u filed=%u fled=%u "
                                 "rows=%u writes=%u coal=%u evict=%u bytes=%zu\n",
                                 static_cast<unsigned long long>(simTick),
                                 static_cast<unsigned>(activeLayer),
                                 aiTick.considered, aiTick.replanned,
                                 aiTick.aiOwned, aiTick.wanderOwned,
                                 aiTick.recalled, aiTick.remembered,
                                 aiTick.memoryFled, aiMem.rows(),
                                 aiMem.writes(), aiMem.coalesced(),
                                 aiMem.evictions(), aiMem.resident_bytes());
                    char intents[256];
                    int at = 0;
                    for (std::uint8_t i = 0; i < game::kIntentCount; ++i) {
                        if (aiTick.byIntent[i] == 0) continue;
                        at += std::snprintf(intents + at,
                                            sizeof(intents) - static_cast<std::size_t>(at),
                                            " %s=%u", game::kIntentName[i],
                                            aiTick.byIntent[i]);
                        if (at >= static_cast<int>(sizeof(intents)) - 1) break;
                    }
                    std::fprintf(stderr, "[aimem] INTENT tick=%llu%s\n",
                                 static_cast<unsigned long long>(simTick), intents);
                }
                const auto profCtlT0 = prof_now();
                controller_step(reg, kSimDt, &activeWorld.gravity());
                (void)game::input_steer_step(reg, activeLayer, &activeWorld.gravity(), simTick);
                prof_add(kProfController, profCtlT0);
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Player, steerProbe);
                // Самосбор — до ходоков и физики: печать бьёт до finalize_deaths, спавн попадает в физику тика
                {
                    const game::SamosborTransition tr_ =
                        game::samosbor_step_floor(
                            samosbor,
                            streamer.floor_seed_of(registry, currentFloor),
                            currentFloor, simTick, simTick + 1ull);
                    if (tr_.activeEnded && !autoStand && !shotPath &&
                        reg.valid(player) && reg.all_of<Controller>(player)) {
                        samosborAutosaveWanted = true;
                    }
                    if (tr_.cycleEnded) {
                        ++samosborCycles;
                    }
                    if (tr_.warningBegan || tr_.activeBegan || tr_.activeEnded ||
                        tr_.cycleEnded) {
                        std::fprintf(stderr,
                                     "[samosbor] tick=%llu floor=%d phase=%u variant=%u "
                                     "count=%u cycles=%u %s%s%s%s\n",
                                     static_cast<unsigned long long>(simTick),
                                     currentFloor,
                                     static_cast<unsigned>(samosbor.phase),
                                     static_cast<unsigned>(samosbor.variant),
                                     static_cast<unsigned>(samosbor.count),
                                     static_cast<unsigned>(samosborCycles),
                                     tr_.warningBegan ? "WARNING " : "",
                                     tr_.activeBegan ? "ACTIVE " : "",
                                     tr_.activeEnded ? "ENDED " : "",
                                     tr_.cycleEnded ? "CYCLE " : "");
                    }
                    {
                        const game::FogTickReport fog = game::samosbor_fog_tick(
                            reg, activeWorld, samosbor, tr_, activeLayer, player,
                            currentFloor,
                            game::danger_for_hostility(
                                spec_for_floor(currentFloor)->hostility),
                            simTick);
                        if (fog.spawned != 0 || fog.despawned != 0) {
                            std::fprintf(stderr,
                                         "[fog] tick=%llu floor=%d +%u -%u "
                                         "target=%u headroom=%u "
                                         "wanted=%u roster=%u\n",
                                         static_cast<unsigned long long>(simTick),
                                         currentFloor,
                                         static_cast<unsigned>(fog.spawned),
                                         static_cast<unsigned>(fog.despawned),
                                         static_cast<unsigned>(fog.target),
                                         static_cast<unsigned>(fog.headroom),
                                         static_cast<unsigned>(fog.wanted),
                                         static_cast<unsigned>(fog.rosterN));
                        }
                    }

                    if (tr_.sealed) {
                        struct SealApplyCtx {
                            Registry* reg;
                            game::NpcPool* pool;
                            const World* world;
                            std::uint64_t tick;
                            Entity observed;
                            std::int16_t observedDmg;
                        } sctx{&reg, &pool, &activeWorld, simTick, player, 0};
                        auto seal_hit = [](Entity target, std::int16_t hpDmg,
                                           std::int16_t psiDmg, void* user) {
                            auto* c = static_cast<SealApplyCtx*>(user);
                            const game::DamageResult dr = game::apply_damage(
                                *c->reg, *c->pool, target, hpDmg,
                                game::DamageChannel::Kinetic, game::kWorldActor,
                                &c->world->grid(), nullptr,
                                &c->world->gravity(), 0u, nullptr, c->tick);
                            if (target == c->observed)
                                c->observedDmg = static_cast<std::int16_t>(
                                    c->observedDmg + dr.applied);
                            if (dr.hit && psiDmg > 0) {
                                if (auto* rpg = c->reg->try_get<game::RpgStats>(target)) {
                                    const std::uint16_t loss =
                                        static_cast<std::uint16_t>(psiDmg);
                                    rpg->psi = rpg->psi > loss
                                                   ? static_cast<std::uint16_t>(
                                                         rpg->psi - loss)
                                                   : 0u;
                                }
                            }
                        };
                        game::SamosborSealReport sr_;
                        const auto var =
                            static_cast<game::SamosborVariant>(samosbor.variant);
                        for (auto e : reg.view<const game::NpcRef, const Transform>()) {
                            if (reg.any_of<game::Dead, game::Corpse, game::MobRef>(e))
                                continue;
                            const Transform& tr = reg.get<const Transform>(e);
                            if (tr.layer != activeLayer) continue;
                            game::samosbor_seal_body(
                                activeWorld, floorRooms, doors.list, doors.lift,
                                game::door_closed, tr.pos, var, sr_, seal_hit, e,
                                &sctx);
                        }
                        for (auto e : reg.view<const game::MobRef, const Transform>()) {
                            if (reg.any_of<game::Dead, game::Corpse>(e)) continue;
                            const Transform& tr = reg.get<const Transform>(e);
                            if (tr.layer != activeLayer) continue;
                            game::samosbor_seal_body(
                                activeWorld, floorRooms, doors.list, doors.lift,
                                game::door_closed, tr.pos, var, sr_, seal_hit, e,
                                &sctx);
                        }
                        samosborDamage = static_cast<std::int16_t>(
                            samosborDamage + sctx.observedDmg);
                    }
                }
                if (reg.valid(player)) {
                    if (auto* ctl_ = reg.try_get<Controller>(player)) {
                        const float sm =
                            locked_now<MoveLock>(reg, player, simTick)
                                ? 0.0f
                                : game::body_quantity(reg, player,
                                                      game::Quantity::Speed, simTick);
                        const Climb* paceOf = reg.try_get<const Climb>(player);
                        const float gait = game::gait_speed(
                            ctl_->run ? game::kRunSpeedMps : game::kWalkSpeedMps,
                            paceOf != nullptr ? paceOf->run : 1.0f);
                        ctl_->moveSpeed = gait * sm *
                                          (paceOf != nullptr ? paceOf->pace : 1.0f);
                    }
                }
                if ((simTick % 60u) == 0u) {
                    std::uint32_t fxRes = 0, fxMob = 0, fxCam = 0, fxRoot = 0;
                    float fxMin = 1.0f;
                    for (auto fe : reg.view<game::EffectSlots, Transform>()) {
                        if (reg.get<Transform>(fe).layer != activeLayer) continue;
                        const bool rooted = locked_now<MoveLock>(reg, fe, simTick);
                        if (!rooted &&
                            !game::effects_any(reg.get<game::EffectSlots>(fe), simTick))
                            continue;
                        if (reg.all_of<Controller>(fe)) ++fxCam;
                        else if (reg.all_of<game::MobRef>(fe)) ++fxMob;
                        else if (reg.all_of<game::NpcRef>(fe)) ++fxRes;
                        else continue;
                        if (rooted) ++fxRoot;
                        const float q = game::body_quantity(reg, fe, game::Quantity::Speed,
                                                            simTick);
                        if (q < fxMin) fxMin = q;
                    }
                    const bool fxAny = fxRes + fxMob + fxCam != 0;
                    if (fxAny || fxCensusLive) {
                        double vSum = 0.0;
                        std::uint32_t vN = 0;
                        for (auto re : reg.view<game::NpcRef, Transform, Velocity>()) {
                            if (reg.get<Transform>(re).layer != activeLayer) continue;
                            if (reg.all_of<Controller>(re)) continue;
                            const vec3& v = reg.get<Velocity>(re).v;
                            vSum += std::sqrt(static_cast<double>(v.x * v.x + v.y * v.y));
                            ++vN;
                        }
                        std::fprintf(stderr,
                                     "[эффект] тик %llu: под эффектом жителей %u, мобов %u, "
                                     "носитель %u, в корне %u | множитель скорости мин %.2f | "
                                     "жители слоя: %u, ср. горизонтальная скорость %.2f м/с\n",
                                     static_cast<unsigned long long>(simTick), fxRes, fxMob,
                                     fxCam, fxRoot, static_cast<double>(fxMin), vN,
                                     vN ? vSum / vN : 0.0);
                    }
                    fxCensusLive = fxAny;
                }
                if (shotAction == "net" && !shotNetDone && reg.valid(player)) {
                    const game::NetworkField* nf = nav.network();
                    if (nav.ready() && nf != nullptr && nf->built()) {
                        auto count_powered_lamps = [&]() -> std::uint32_t {
                            std::uint32_t lit = 0u;
                            for (auto le : reg.view<const Transform, const game::PropLight,
                                                    const game::StaticPropTag>()) {
                                const game::PropLight& pl =
                                    reg.get<const game::PropLight>(le);
                                if (reg.get<const Transform>(le).layer != activeLayer ||
                                    pl.slot >= g_lampTable.level.size())
                                    continue;
                                if (g_lampTable.level[pl.slot] > 0.0f) ++lit;
                            }
                            return lit;
                        };
                        const std::uint32_t sources =
                            static_cast<std::uint32_t>(nf->sourceCount);
                        game::lamp_levels_step(reg, activeLayer, g_lampTable, nf, simTick);
                        const std::uint32_t lamps0 = count_powered_lamps();
                        const bool step1 = sources > 0u && lamps0 > 0u;

                        std::uint16_t testedSw = game::kNoNetworkNode;
                        std::uint32_t lampsOff = lamps0;
                        std::uint32_t lampsBack = 0u;
                        bool step2 = false;
                        bool step3 = false;
                        for (std::size_t ni = 0; ni < nf->nodes.size(); ++ni) {
                            const game::NetworkNode& nd = nf->nodes[ni];
                            if (nd.domain !=
                                    static_cast<std::uint8_t>(game::NetworkDomain::Power) ||
                                nd.kind !=
                                    static_cast<std::uint8_t>(game::NetworkNodeKind::Switch) ||
                                nd.enabled == 0u)
                                continue;
                            const auto swId = static_cast<std::uint16_t>(ni);
                            if (!nav.set_network_node_enabled(swId, false, simTick)) continue;
                            game::lamp_levels_step(reg, activeLayer, g_lampTable,
                                                   nav.network(), simTick);
                            const std::uint32_t offCnt = count_powered_lamps();
                            (void)nav.set_network_node_enabled(swId, true, simTick);
                            game::lamp_levels_step(reg, activeLayer, g_lampTable,
                                                   nav.network(), simTick);
                            const std::uint32_t backCnt = count_powered_lamps();
                            testedSw = swId;
                            lampsOff = offCnt;
                            lampsBack = backCnt;
                            if (offCnt < lamps0 && backCnt > offCnt) {
                                step2 = true;
                                step3 = backCnt == lamps0;
                                break;
                            }
                        }

                        std::uint32_t waterCi = static_cast<std::uint32_t>(kMacroCells);
                        const std::size_t wDomIdx =
                            static_cast<std::size_t>(game::NetworkDomain::Water);
                        if (nf->has_domain(game::NetworkDomain::Water)) {
                            for (const game::NetworkRouteCell& rc : nf->routes) {
                                if (rc.domain != static_cast<std::uint8_t>(
                                                     game::NetworkDomain::Water) ||
                                    rc.broken != 0u || rc.ci >= kMacroCells ||
                                    activeWorld.masks().shielded_cell(rc.ci) ||
                                    activeWorld.grid().masks()[rc.ci].empty() ||
                                    nf->cellSource[wDomIdx][rc.ci] ==
                                        game::kNoNetworkSource)
                                    continue;
                                waterCi = rc.ci;
                                break;
                            }
                        }
                        std::size_t nBreach = 0u;
                        int waterPoured = 0;
                        std::uint32_t waterBefore = 0u;
                        std::uint32_t waterAfter = 0u;
                        if (waterCi < kMacroCells) {
                            int wx = 0;
                            int wy = 0;
                            int wz = 0;
                            game::network_cell_coords(waterCi, wx, wy, wz);
                            waterBefore = medium_level_at(activeWorld, waterCi) & 0xFFFFu;
                            if (SubField<CellType>* sm =
                                    activeWorld.subfields().find<CellType>(kSubMaterialName);
                                sm != nullptr && sm->paged(waterCi))
                                sm->drop_page(waterCi);
                            activeWorld.grid().clear_cell(wx, wy, wz);
                            medium_recount_if_present(activeWorld, waterCi);
                            std::vector<std::uint32_t> netDirty{waterCi};
                            geometry_changed(game::GeomWriter::Carve, activeLayer,
                                             netDirty, 0x4E4554u);
                            if (game::NetworkField* nfMut = nav.network_mut();
                                nfMut != nullptr && nfMut->built()) {
                                game::NetworkBreach bBuf[16]{};
                                nBreach = game::network_take_breaches(*nfMut, bBuf, 16u);
                                int budget = 128;
                                for (std::size_t bi = 0; bi < nBreach && budget > 0; ++bi) {
                                    const game::NetworkBreach& b = bBuf[bi];
                                    if (b.breachMode !=
                                            static_cast<std::uint8_t>(
                                                game::NetworkBreachMode::Leak) ||
                                        b.material == kCellAir || b.material >= kMatCount ||
                                        b.atomsPerSec == 0u)
                                        continue;
                                    int bx = 0;
                                    int by = 0;
                                    int bz = 0;
                                    game::network_cell_coords(b.ci, bx, by, bz);
                                    const vec3 leakPos{
                                        (static_cast<float>(bx) + 0.5f) * kCellSize,
                                        (static_cast<float>(by) + 0.5f) * kCellSize,
                                        (static_cast<float>(bz) + 0.5f) * kCellSize};
                                    const int want = std::min(
                                        static_cast<int>(b.atomsPerSec), budget);
                                    const int poured = giga::pour_matter(
                                        activeWorld, leakPos, b.material, want,
                                        excretedCells);
                                    if (poured > 0) {
                                        waterPoured += poured;
                                        budget -= poured;
                                    }
                                }
                            }
                            waterAfter = medium_level_at(activeWorld, waterCi) & 0xFFFFu;
                        }
                        const bool step4 =
                            nBreach > 0u && waterPoured > 0 && waterAfter > waterBefore;
                        const bool allOk = step1 && step2 && step3 && step4;
                        std::fprintf(
                            stderr,
                            "[net] floor=%d sources=%u lamps=%u->%u->%u switch=%u "
                            "water_cell=%u breaches=%zu poured=%d water_quanta=%u->%u\n",
                            currentFloor, sources, lamps0, lampsOff, lampsBack,
                            static_cast<unsigned>(testedSw), waterCi, nBreach,
                            waterPoured, waterBefore, waterAfter);
                        std::fprintf(stderr, "[net] %s\n",
                                     allOk ? "PROOF=GREEN" : "PROOF=RED");
                        if (!allOk) exitCode = 1;
                        shotNetDone = true;
                        if (!shotPath) running = false;
                    } else if (++shotNetWaitTicks >= 1200u) {
                        std::fprintf(stderr,
                                     "[net] TIMEOUT floor=%d nav_ready=%d net_built=%d\n",
                                     currentFloor, nav.ready() ? 1 : 0,
                                     (nf != nullptr && nf->built()) ? 1 : 0);
                        std::fprintf(stderr, "[net] PROOF=RED\n");
                        exitCode = 1;
                        shotNetDone = true;
                        if (!shotPath) running = false;
                    }
                }
                if (shotPath) {
                    if (shotOrbit && reg.valid(player)) {
                        auto& cam = reg.get<Controller>(player);
                        cam.yaw += 0.015f;
                    }
                    if (shotAction == "rpgcmbt" && reg.valid(player)) {
                        // RPGCMBT-SHOT: force a loud sheet so scaled melee
                        // is visible in stderr + HUD (random_rpg is modest).
                        static bool rpgcmbtSheet = false;
                        if (!rpgcmbtSheet) {
                            game::RpgStats sheet = game::fresh_rpg(10);
                            sheet.attr[0] = 20;  // STR
                            sheet.attr[1] = 20;  // AGI
                            sheet.attr[2] = 5;   // INT
                            sheet.attrPoints = 3;
                            sheet.psi = game::max_psi(sheet);
                            reg.emplace_or_replace<game::RpgStats>(player,
                                                                   sheet);
                            if (const game::NpcRef* nr =
                                    reg.try_get<game::NpcRef>(player)) {
                                if (pool.valid(nr->id)) {
                                    const std::int16_t mh =
                                        static_cast<std::int16_t>(
                                            game::max_hp(sheet));
                                    pool.max_hp(nr->id) = mh;
                                    if (pool.hp(nr->id) < mh)
                                        pool.hp(nr->id) = mh;
                                }
                            }
                            rpgcmbtSheet = true;
                            std::fprintf(stderr,
                                         "[rpgcmbt] forced sheet "
                                         "lvl=%u str=%u agi=%u int=%u\n",
                                         sheet.level, sheet.attr[0],
                                         sheet.attr[1], sheet.attr[2]);
                        }
                        // Hold attack every tick (same as wall/attack).
                        attackHeld = true;
                    } else if (shotAction == "mag" && reg.valid(player)) {
                        static bool magForced = false;
                        static int magLastRideLog = -1;
                        static std::uint16_t magStamp = 7;
                        static game::ItemId magGun = game::kInvalidItem;
                        if (!magForced) {
                            game::ItemId gun = game::kInvalidItem;
                            for (const game::ItemId i : game::item_rows()) {
                                if (const game::RangedDef* d =
                                        game::ranged_for_item(i)) {
                                    if (d->pellets == 1 && d->magazine >= 8 &&
                                        d->dmg >= 20) {
                                        gun = i;
                                        break;
                                    }
                                }
                            }
                            if (gun == game::kInvalidItem) {
                                std::fprintf(stderr, "[mag] FORCE FAIL no gun\n");
                                magForced = true;
                            } else if (const game::NpcRef* nr =
                                           reg.try_get<game::NpcRef>(player)) {
                                if (pool.valid(nr->id)) {
                                    const game::RangedDef& def =
                                        *game::ranged_for_item(gun);
                                    game::Inventory& inv = pool.inventory(nr->id);
                                    inv.slots[0] = game::ItemSlot{gun, 1, magStamp};
                                    inv.slots[1] = game::ItemSlot{def.ammo, 30};
                                    if (game::Equipped* meq = reg.try_get<game::Equipped>(player))
                                        (void)game::equip_hand(inv, *meq, 0u, false);
                                    game::PlayerRanged pr{};
                                    pr.hand[0].weapon = gun;
                                    pr.shots = 42;
                                    pr.hits = 13;
                                    reg.emplace_or_replace<game::PlayerRanged>(
                                        player, pr);
                                    magGun = gun;
                                    magForced = true;
                                    std::fprintf(stderr,
                                                 "[mag] FORCE gun=%u name=%s "
                                                 "mag=%u/%u shots=%u hits=%u\n",
                                                 static_cast<unsigned>(game::item_bits(gun)),
                                                 game::item_name(gun),
                                                 static_cast<unsigned>(inv.slots[0].charge),
                                                 static_cast<unsigned>(def.magazine),
                                                 pr.shots, pr.hits);
                                }
                            }
                        }
                        // Log once per completed ride (and once at force with done=0).
                        if (magForced && shotRideDone != magLastRideLog) {
                            magLastRideLog = shotRideDone;
                            const game::PlayerRanged* pr =
                                reg.try_get<game::PlayerRanged>(player);
                            unsigned mag = 0u;
                            if (const game::NpcRef* mr = reg.try_get<game::NpcRef>(player);
                                mr != nullptr && pool.valid(mr->id))
                                for (const game::ItemSlot& sl : pool.inventory(mr->id).slots)
                                    if (sl.item == magGun) mag = game::charge_of(sl);
                            const unsigned wpn =
                                pr ? static_cast<unsigned>(game::item_bits(pr->hand[0].weapon))
                                   : 0u;
                            const unsigned sh = pr ? pr->shots : 0u;
                            const unsigned hi = pr ? pr->hits : 0u;
                            const int ok =
                                (pr && mag == magStamp &&
                                 pr->hand[0].weapon == magGun &&
                                 pr->shots == 42u &&
                                 pr->hits == 13u)
                                    ? 1
                                    : 0;
                            std::fprintf(stderr,
                                         "[mag] RIDE done=%d has=%d mag=%u "
                                         "weapon=%u shots=%u hits=%u ok=%d\n",
                                         shotRideDone, pr ? 1 : 0, mag, wpn, sh,
                                         hi, ok);
                        }
                    } else if (shotAction == "attack") {
                        attackHeld = true;
                    } else if (shotAction == "interact") {
                        interactWanted = true;
                    } else if (shotAction == "grenade" && reg.valid(player) &&
                               shotFramesSeen >= 30) {
                        static bool grenForced = false;
                        static bool grenThrown = false;
                        static std::int16_t grenHpBefore = 0;
                        if (!grenForced) {
                            game::ItemId gid = game::kInvalidItem;
                            for (const game::ItemId i : game::item_rows())
                                if (const game::RangedDef* d =
                                        game::ranged_for_item(i))
                                    if (game::ranged_is_explosive(*d) &&
                                        game::ranged_is_thrown(i)) { gid = i; break; }
                            if (gid == game::kInvalidItem) {
                                std::fprintf(stderr, "[gren] FORCE FAIL no throwable\n");
                                grenForced = true;
                            } else if (const game::NpcRef* nrg =
                                           reg.try_get<game::NpcRef>(player)) {
                                if (pool.valid(nrg->id)) {
                                    const game::RangedDef& gd =
                                        *game::ranged_for_item(gid);
                                    pool.inventory(nrg->id).slots[0] =
                                        game::ItemSlot{gid, 3};
                                    grenForced = true;
                                    const game::PropDef& gp = game::prop_def(
                                        static_cast<game::PropId>(
                                            gd.thrownPropId));
                                    const std::uint16_t gpEqG =
                                        game::prop_blast_eq_g(gp);
                                    std::fprintf(
                                        stderr,
                                        "[gren] FORCE item=%u name=%s dmg=%d "
                                        "blast=%.1f m fuse=%.1f s (ВВ %u г)\n",
                                        static_cast<unsigned>(game::item_bits(gid)),
                                        game::item_name(gid),
                                        static_cast<int>(
                                            game::charge_dmg(gpEqG)),
                                        game::charge_radius_m(gpEqG),
                                        gd.fuseDs * 0.1f,
                                        static_cast<unsigned>(gpEqG));
                                }
                            }
                        }
                        if (grenForced && !grenThrown) {
                            // Look down. "Кидай и прячься" without the second half.
                            auto& gcam = reg.get<Controller>(player);
                            gcam.pitch = -1.5f;
                            std::int16_t mx = 0;
                            game::entity_health(reg, pool, player, grenHpBefore, mx);
                            throwWanted = true;
                            grenThrown = true;
                            std::fprintf(stderr,
                                         "[gren] THROW at own feet, hp before=%d/%d\n",
                                         grenHpBefore, mx);
                        } else if (grenThrown) {
                            // One line per frame until the fuse ends it, so the drop
                            // is visible as a NUMBER and at a readable moment.
                            std::int16_t hp = 0, mx = 0;
                            static bool grenReported = false;
                            if (!grenReported &&
                                game::entity_health(reg, pool, player, hp, mx) &&
                                hp < grenHpBefore) {
                                grenReported = true;
                                std::fprintf(
                                    stderr,
                                    "[gren] OWN BLAST hp %d -> %d (took %d) — "
                                    "осколки бьют и владельца\n",
                                    grenHpBefore, hp,
                                    static_cast<int>(grenHpBefore - hp));
                            }
                        }
                    } else if (shotAction == "corp" && reg.valid(player) &&
                               shotFramesSeen >= 30) {
                        const vec3 ppos = reg.get<Transform>(player).pos;
                        bool corpseNear = false;
                        for (auto cEnt :
                             reg.view<const game::Corpse, const Transform>()) {
                            if (reg.get<const Transform>(cEnt).layer !=
                                activeLayer)
                                continue;
                            const vec3& cpos =
                                reg.get<const Transform>(cEnt).pos;
                            if (wrap_dist2(ppos, cpos, kWorldExtent) <
                                2.2f * 2.2f) {
                                corpseNear = true;
                                break;
                            }
                        }
                        if (corpseNear && !shotActionConsumed) {
                            if (g_focus.what == game::Focus::What::Entity &&
                                g_focus.kind == game::InteractKind::Corpse) {
                                interactWanted = true;
                                std::fprintf(stderr,
                                             "[corp] corpse UNDER AIM "
                                             "(d=%.2f) — interact\n",
                                             g_focus.dist);
                                shotActionConsumed = true;
                            }
                        } else if (!corpseNear) {
                            Entity bestMob = entt::null;
                            float bestD2 = 1.0e12f;
                            for (auto me :
                                 reg.view<const game::MobRef,
                                          const Transform>()) {
                                if (reg.all_of<game::Dead>(me)) continue;
                                const Transform& tr =
                                    reg.get<const Transform>(me);
                                if (tr.layer != activeLayer) continue;
                                const float d2 =
                                    wrap_dist2(ppos, tr.pos, kWorldExtent);
                                if (d2 < bestD2) {
                                    bestD2 = d2;
                                    bestMob = me;
                                }
                            }
                            if (bestMob != entt::null) {
                                attackHeld = true;
                                static int corpAtkLog = 0;
                                if ((corpAtkLog++ % 120) == 0) {
                                    std::fprintf(
                                        stderr,
                                        "[corp] attack mob d=%.2f "
                                        "floor=%d\n",
                                        std::sqrt(bestD2), currentFloor);
                                }
                            } else if ((simTick % 240u) == 0u) {
                                std::fprintf(stderr,
                                             "[corp] no live mob on layer "
                                             "(floor %d)\n",
                                             currentFloor);
                            }
                        }
                    } else if (shotAction == "wall" && reg.valid(player) &&
                               shotFramesSeen >= 30 && nav.ready()) {
                        // Face+walk owned by early block (post-input.apply,
                        // pre-controller_step). Here: hold melee + log only.
                        attackHeld = true;
                        static int wallLog = 0;
                        if ((wallLog++ % 120) == 0) {
                            const Transform& ptr = reg.get<Transform>(player);
                            const MacroGrid& g =
                                stack.layer(activeLayer).grid();
                            const float cx = ptr.pos.x;
                            const float cy = ptr.pos.y;
                            const float cz = ptr.pos.z;
                            const float eyeZ = cz + 0.7f;
                            float bestD2 = 1.0e12f;
                            for (int pass = 0; pass < 2 && bestD2 >= 1.0e12f;
                                 ++pass) {
                                const float sampleZ =
                                    pass == 0 ? eyeZ : (eyeZ - kCellSize);
                                const int gz =
                                    static_cast<int>(sampleZ / kCellSize);
                                if (gz < 0 || gz >= kMacroDim) continue;
                                for (int ox = -8; ox <= 8; ++ox) {
                                    for (int oy = -8; oy <= 8; ++oy) {
                                        if (ox == 0 && oy == 0) continue;
                                        const float px =
                                            cx + static_cast<float>(ox) *
                                                     kCellSize;
                                        const float py =
                                            cy + static_cast<float>(oy) *
                                                     kCellSize;
                                        const int gx = wrap_macro(
                                            static_cast<int>(px / kCellSize));
                                        const int gy = wrap_macro(
                                            static_cast<int>(py / kCellSize));
                                        if (g.cell(gx, gy, wrap_macro(gz)) ==
                                            kCellAir)
                                            continue;
                                        const float dx = wrap_delta_f(
                                            cx, px, kWorldExtent);
                                        const float dy = wrap_delta_f(
                                            cy, py, kWorldExtent);
                                        const float d2 = dx * dx + dy * dy;
                                        if (d2 < bestD2) bestD2 = d2;
                                    }
                                }
                            }
                            const bool fly =
                                reg.all_of<Controller>(player)
                                    ? reg.get<Controller>(player).fly
                                    : false;
                            std::fprintf(
                                stderr,
                                "[wall] melee toward solid d=%.2f "
                                "floor=%d baking=%d fly=%d\n",
                                bestD2 < 1.0e12f ? std::sqrt(bestD2)
                                                 : -1.0f,
                                currentFloor,
                                nav.baking() ? 1 : 0, fly ? 1 : 0);
                        }
                    } else if (!shotActionConsumed && shotAction == "lut") {
                        game::loot_probe_print(4000);
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "macro") {
                        game::macro_probe_print(pool, macroSim);
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "carve" &&

                               shotFramesSeen >= 30 && nav.ready()) {
                        consoleCtx.carveRadius = 1.5f;
                        consoleCtx.carvePower = 0xFFFF;
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "effekt" &&
                               shotFramesSeen >= 450) {
                        auto hitFx = [](std::uint8_t k) -> std::span<const game::EffectId> {
                            if (k >= game::kMobKindCount) return {};
                            return game::act_effects(game::mob_act(
                                game::kMobTable[k], game::ActDelivery::Projectile));
                        };
                        std::uint8_t kind = 0;
                        while (kind < game::kMobKindCount && hitFx(kind).empty()) ++kind;
                        std::uint32_t bodies = 0;
                        for (auto re : reg.view<game::NpcRef, Transform>()) {
                            if (reg.get<Transform>(re).layer != activeLayer) continue;
                            for (const game::EffectId id : hitFx(kind))
                                (void)game::effect_apply(reg, re, id, simTick);
                            ++bodies;
                        }
                        std::fprintf(stderr,
                                     "[эффект] ПРИБОР: эффекты удара строки моба %u (%zu шт.) "
                                     "на %u тел слоя, носитель камеры среди них\n",
                                     static_cast<unsigned>(kind),
                                     hitFx(kind).size(), bodies);
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "zamok" &&
                               shotFramesSeen >= 450 && reg.valid(player)) {
                        std::uint32_t boxes = 0, locked = 0;
                        std::vector<Entity> safes;
                        for (auto ce : reg.view<const game::Container, const Transform>()) {
                            if (reg.get<const Transform>(ce).layer != activeLayer) continue;
                            ++boxes;
                            if (game::container_lock(reg, ce) == game::kNoCond) continue;
                            ++locked;
                            safes.push_back(ce);
                        }
                        std::uint32_t withItem = 0, lyingOnce = 0, openBare = 0,
                                      openOwn = 0, openForeign = 0;
                        const auto* nr = reg.try_get<game::NpcRef>(player);
                        if (nr != nullptr && pool.valid(nr->id)) {
                            game::Inventory& bag = pool.inventory(nr->id);
                            const game::Inventory saved = bag;
                            for (std::size_t k = 0; k < safes.size(); ++k) {
                                const Entity safe = safes[k];
                                const game::ItemId own = game::need_item_of(reg, safe);
                                if (own == game::kInvalidItem) continue;
                                ++withItem;
                                std::uint32_t lying = 0;
                                for (auto ce : reg.view<const game::Container>())
                                    lying += static_cast<std::uint32_t>(game::inventory_count(
                                        reg.get<const game::Container>(ce).inv, own));
                                if (lying == 1) ++lyingOnce;
                                const game::ItemId foreign =
                                    safes.size() > 1
                                        ? game::need_item_of(reg, safes[(k + 1) % safes.size()])
                                        : game::kInvalidItem;
                                const game::CondId lock = game::container_lock(reg, safe);
                                const game::CondCtx cc{.view = &condView, .self = player, .item = own};
                                bag.clear();
                                if (game::cond_eval(cc, lock)) ++openBare;
                                if (foreign != game::kInvalidItem && foreign != own) {
                                    (void)game::inventory_give(bag, foreign, 1);
                                    if (game::cond_eval(cc, lock)) ++openForeign;
                                    bag.clear();
                                }
                                (void)game::inventory_give(bag, own, 1);
                                if (game::cond_eval(cc, lock)) ++openOwn;
                            }
                            bag = saved;
                        }
                        std::fprintf(stderr,
                                     "[замок] ПРИБОР: ящиков %u, под замком %u, с нужным "
                                     "предметом %u; предмет лежит ровно в одном ящике у %u; "
                                     "открыто без него %u, своим %u, чужим %u; экземпляров "
                                     "в таблице %zu\n",
                                     boxes, locked, withItem, lyingOnce, openBare, openOwn,
                                     openForeign, g_itemInstances.rows.size());
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "zhelanie" &&
                               shotFramesSeen >= 450 && reg.valid(player) &&
                               reg.all_of<game::NpcRef, game::RpgStats>(player)) {
                        const char* kNeedName[] = {"нет", "ранен", "жажда", "голод",
                                                   "без патронов", "сломано"};
                        std::uint32_t bodies = 0;
                        std::uint32_t byNeed[6] = {};
                        std::vector<std::pair<Entity, game::NpcId>> customers;
                        for (auto e : reg.view<const game::NpcRef, const Transform>()) {
                            if (e == player || reg.get<const Transform>(e).layer != activeLayer)
                                continue;
                            if (reg.any_of<game::Dead, game::Corpse>(e)) continue;
                            const game::NpcRef& r = reg.get<const game::NpcRef>(e);
                            if (!game::npc_ref_current(pool, r) || !pool.alive(r.id)) continue;
                            ++bodies;
                            const game::NeedAsk ask = game::desire_need(pool, r.id, 0);
                            ++byNeed[static_cast<int>(ask.need)];
                            if (ask.need != game::Urgent::None) customers.push_back({e, r.id});
                        }
                        std::fprintf(stderr,
                                     "[желание] ПРИБОР: жителей слоя %u; нужда: нет %u, ранен %u, "
                                     "жажда %u, голод %u, без патронов %u, сломано %u\n",
                                     bodies, byNeed[0], byNeed[1], byNeed[2], byNeed[3],
                                     byNeed[4], byNeed[5]);
                        if (customers.size() < 2) {
                            std::uint32_t induced = 0;
                            for (auto e : reg.view<const game::NpcRef, const Transform>()) {
                                if (customers.size() >= 2) break;
                                if (e == player ||
                                    reg.get<const Transform>(e).layer != activeLayer ||
                                    reg.any_of<game::Dead, game::Corpse>(e))
                                    continue;
                                const game::NpcRef& r = reg.get<const game::NpcRef>(e);
                                if (!game::npc_ref_current(pool, r) || !pool.alive(r.id)) continue;
                                if (game::desire_need(pool, r.id, 0).need != game::Urgent::None)
                                    continue;
                                const float keep = pool.needs(r.id).water;
                                pool.needs(r.id).water = game::kWaterWarnAt - 1.0f;
                                if (game::desire_need(pool, r.id, 0).need == game::Urgent::None) {
                                    pool.needs(r.id).water = keep;
                                    continue;
                                }
                                customers.push_back({e, r.id});
                                ++induced;
                            }
                            std::fprintf(stderr,
                                         "[желание] ПРИБОР: своей нужды мало — наведена жажда у %u\n",
                                         induced);
                        }
                        const game::NpcId me = reg.get<game::NpcRef>(player).id;
                        auto talk = [&](Entity body, game::NpcId id) {
                            game::ConvContext cc;
                            cc.cond = &condView;
                            cc.reg = &reg;
                            cc.pool = &pool;
                            cc.player = player;
                            cc.npcBody = body;
                            cc.npc = id;
                            cc.speech = &speechMem;
                            cc.desires = &g_desires;
                            cc.bus = &bus;
                            cc.tick = simTick;
                            char said[512];
                            cc.line = said;
                            cc.lineCap = sizeof said;
                            game::ConvState st;
                            game::ConvOption opts[game::kConvMaxOptions];
                            std::size_t n = 0, pick = 0;
                            if (game::conv_enter(cc, game::kVerbSocial, st))
                                n = game::conv_options(cc, st, opts, game::kConvMaxOptions);
                            while (pick < n && opts[pick].door != game::ConvDoor::Desire) ++pick;
                            if (pick == n) {
                                std::fprintf(stderr,
                                             "[желание] ПРИБОР:   ответа с дверью желания нет\n");
                                return;
                            }
                            const game::ConvStep step = game::conv_choose(cc, st, pick);
                            std::fprintf(stderr,
                                         "[желание] ПРИБОР:   «%s» (итог %s, желаний %zu)\n", said,
                                         game::dialogue_said_name(step.door, step.program,
                                                                  step.move, step.said),
                                         g_desires.rows.size());
                        };
                        auto row_of = [&](game::NpcId id) -> const game::Desire* {
                            for (const game::Desire& d : g_desires.rows)
                                if (d.customer == pool.handle(id)) return &d;
                            return nullptr;
                        };
                        if (!customers.empty()) {
                            const auto [aBody, aId] = customers[0];
                            shotZhelanieXp0 = game::xp_total(reg.get<game::RpgStats>(player));
                            std::fprintf(stderr, "[желание] ПРИБОР: заказчик %u, нужда %s\n",
                                         aId, kNeedName[static_cast<int>(
                                                  game::desire_need(pool, aId, 0).need)]);
                            talk(aBody, aId);
                            const game::Desire* d = row_of(aId);
                            if (d != nullptr) {
                                const game::ItemId want = game::item_of_row(d->target.id);
                                const std::uint16_t n = d->amount;
                                shotZhelanieXpWant = game::kQuestTable[d->quest].fulfilXp;
                                talk(aBody, aId);
                                (void)game::inventory_give(pool.inventory(me), want, n);
                                const std::int64_t custBefore =
                                    game::inventory_count(pool.inventory(aId), want);
                                const std::int64_t mineBefore =
                                    game::inventory_count(pool.inventory(me), want);
                                talk(aBody, aId);
                                std::fprintf(stderr,
                                             "[желание] ПРИБОР: сдача %s ×%u — у заказчика %lld → "
                                             "%lld, у исполнителя %lld → %lld, строка %s\n",
                                             game::item_name(want), static_cast<unsigned>(n),
                                             static_cast<long long>(custBefore),
                                             static_cast<long long>(game::inventory_count(
                                                 pool.inventory(aId), want)),
                                             static_cast<long long>(mineBefore),
                                             static_cast<long long>(game::inventory_count(
                                                 pool.inventory(me), want)),
                                             row_of(aId) == nullptr        ? "ПРОПАЛА"
                                             : row_of(aId)->amount == 0    ? "исполнена, отдыхает"
                                                                           : "ОТКРЫТА");
                                talk(aBody, aId);
                                const game::NpcHandle meH = pool.handle(me);
                                const game::NpcHandle aH = pool.handle(aId);
                                const std::int64_t debt0 = game::desire_debt(g_desires, aH, meH);
                                game::Inventory& aInv = pool.inventory(aId);
                                const game::BarterTerms terms = game::barter_terms_for(
                                    static_cast<game::Faction>(pool.faction(aId)));
                                const game::Equipped* aEq = reg.try_get<game::Equipped>(aBody);
                                int pickSlot = -1;
                                for (int i = 0; i < game::kInvSlots; ++i) {
                                    const game::ItemSlot& sl = aInv.slots[i];
                                    if (sl.count == 0 || !game::item_valid(sl.item) ||
                                        game::item_def(sl.item).parPct != 0)
                                        continue;
                                    if (aEq != nullptr && game::equip_holds(*aEq, i))
                                        continue;
                                    const auto price = [&](int k) {
                                        return game::item_def(aInv.slots[k].item).value *
                                               static_cast<std::int64_t>(aInv.slots[k].count);
                                    };
                                    if (pickSlot < 0 || price(i) < price(pickSlot)) pickSlot = i;
                                }
                                if (pickSlot >= 0) {
                                    const game::ItemId took = aInv.slots[pickSlot].item;
                                    game::Inventory& mInv = pool.inventory(me);
                                    const std::int64_t rub0 = game::inventory_money(mInv);
                                    game::BarterOffer whole{};
                                    game::barter_offer_step(whole, game::BarterSide::Their, aInv,
                                                            aEq, pickSlot, kWholeStack);
                                    const game::BarterPreview bp = game::barter_commit(
                                        mInv, reg.try_get<game::Equipped>(player), aInv, aEq,
                                        whole, terms, debt0);
                                    if (bp.ok)
                                        game::desire_settle(g_desires, aH, meH, bp.creditUsed);
                                    std::fprintf(stderr,
                                                 "[желание] ПРИБОР: торг в счёт долга — взял %s "
                                                 "(цена %lld): сделка %s, долг %lld → %lld, рублей у "
                                                 "исполнителя %lld → %lld\n",
                                                 game::item_name(took),
                                                 static_cast<long long>(bp.takeCost),
                                                 bp.ok ? "прошла" : "НЕ ПРОШЛА",
                                                 static_cast<long long>(debt0),
                                                 static_cast<long long>(
                                                     game::desire_debt(g_desires, aH, meH)),
                                                 static_cast<long long>(rub0),
                                                 static_cast<long long>(game::inventory_money(mInv)));
                                }
                                talk(aBody, aId);
                                shotZhelaniePending = true;
                            }
                        }
                        if (customers.size() >= 2) {
                            const auto [bBody, bId] = customers[1];
                            talk(bBody, bId);
                            if (const game::Desire* d = row_of(bId)) {
                                const game::ItemId want = game::item_of_row(d->target.id);
                                (void)game::inventory_give(pool.inventory(bId), want, d->amount);
                                std::fprintf(stderr,
                                             "[желание] ПРИБОР: заказчик %u добыл %s ×%u сам\n",
                                             bId, game::item_name(want),
                                             static_cast<unsigned>(d->amount));
                                talk(bBody, bId);
                                std::fprintf(stderr, "[желание] ПРИБОР: его желание %s\n",
                                             row_of(bId) != nullptr ? "открыто (верно)"
                                                                    : "ЗАКРЫТО САМО");
                            }
                        }
                        game::ItemId tool = game::kInvalidItem;
                        for (const game::ItemId id : game::item_rows())
                            if (tool == game::kInvalidItem && game::item_durability(id) > 0 &&
                                game::item_def(id).spawnWeight > 0)
                                tool = id;
                        Entity cBody = entt::null;
                        game::NpcId cId = game::kInvalidNpc;
                        for (auto e : reg.view<const game::NpcRef, const Transform>()) {
                            if (e == player || reg.get<const Transform>(e).layer != activeLayer ||
                                reg.any_of<game::Dead, game::Corpse>(e))
                                continue;
                            const game::NpcRef& r = reg.get<const game::NpcRef>(e);
                            if (!game::npc_ref_current(pool, r) || !pool.alive(r.id) ||
                                row_of(r.id) != nullptr ||
                                game::desire_need(pool, r.id, 0).need != game::Urgent::None)
                                continue;
                            cBody = e;
                            cId = r.id;
                            break;
                        }
                        if (tool != game::kInvalidItem && cId != game::kInvalidNpc) {
                            constexpr std::uint16_t kWorn = 1;
                            (void)game::inventory_give(pool.inventory(cId), tool, 1, kWorn);
                            std::fprintf(stderr,
                                         "[желание] ПРИБОР: заказчику %u дан сломанный %s, нужда %s\n",
                                         cId, game::item_name(tool),
                                         kNeedName[static_cast<int>(
                                             game::desire_need(pool, cId, 0).need)]);
                            talk(cBody, cId);
                            (void)game::inventory_give(pool.inventory(me), tool, 1, kWorn);
                            talk(cBody, cId);
                            (void)game::inventory_give(pool.inventory(me), tool, 1);
                            talk(cBody, cId);
                            std::fprintf(stderr,
                                         "[желание] ПРИБОР: после целой замены нужда заказчика %s\n",
                                         kNeedName[static_cast<int>(
                                             game::desire_need(pool, cId, 0).need)]);
                        }
                        saveWanted = true;
                        shotActionConsumed = true;
                    } else if (shotAction == "zhelanie" && shotZhelaniePending &&
                               shotFramesSeen >= 460 && reg.valid(player)) {
                        shotZhelaniePending = false;
                        shell.window = UiWindow::Journal;
                        const std::uint64_t xp1 = game::xp_total(reg.get<game::RpgStats>(player));
                        std::fprintf(stderr,
                                     "[желание] ПРИБОР: опыт исполнителя %llu → %llu (+%llu, цена "
                                     "строки %u)\n",
                                     static_cast<unsigned long long>(shotZhelanieXp0),
                                     static_cast<unsigned long long>(xp1),
                                     static_cast<unsigned long long>(xp1 - shotZhelanieXp0),
                                     shotZhelanieXpWant);
                    } else if (!shotActionConsumed && shotAction == "atomy" &&
                               shotFramesSeen >= 450) {
                        shotActionConsumed = true;
                        using game::CondAtomKind;
                        auto ask = [&](CondAtomKind k, Entity e, std::uint8_t arg,
                                       std::uint32_t row, std::int32_t& out) {
                            game::CondAtom a;
                            a.kind = k;
                            a.role = game::CondRole::Partner;
                            a.arg = arg;
                            if (row != 0) a.obj = {game::ObjectKind::Item, 0, 0, row};
                            return game::cond_ask({.view = &condView, .self = player, .partner = e},
                                                  a, out);
                        };
                        std::uint32_t bodies = 0, levelSum = 0, levelMax = 0, perks = 0;
                        std::uint32_t wornBodies = 0, wornSeen = 0;
                        std::uint32_t fac[game::kFactionCount] = {}, room[2] = {};
                        std::uint32_t offers[game::kVerbCount] = {};
                        std::uint32_t phase[4] = {}, relB[5] = {}, relNo = 0;
                        constexpr game::VerbId kDeedVerbs[] = {game::kVerbKill, game::kVerbStrike,
                                                               game::kVerbRob, game::kVerbHeal,
                                                               game::kVerbToilet};
                        std::uint32_t deedBodies[5] = {}, deedSum[5] = {};
                        for (auto pe : reg.view<game::NpcRef, game::RpgStats, Transform>()) {
                            if (reg.get<Transform>(pe).layer != activeLayer || pe == player) continue;
                            if (reg.any_of<game::Dead, game::Corpse>(pe)) continue;
                            ++bodies;
                            std::int32_t v = 0;
                            if (ask(CondAtomKind::Level, pe, 0, 0, v)) {
                                levelSum += static_cast<std::uint32_t>(v);
                                if (static_cast<std::uint32_t>(v) > levelMax)
                                    levelMax = static_cast<std::uint32_t>(v);
                            }
                            for (game::PerkId p = 0; p < game::kPerkCount; ++p)
                                if (ask(CondAtomKind::Perk, pe, p, 0, v)) perks += static_cast<std::uint32_t>(v);
                            if (const auto* eq = reg.try_get<game::Equipped>(pe)) {
                                const game::Inventory& inv = pool.inventory(reg.get<game::NpcRef>(pe).id);
                                for (const game::EquipSlot sl : {game::EquipSlot::Weapon,
                                                                 game::EquipSlot::Armor,
                                                                 game::EquipSlot::Tool}) {
                                    const game::ItemId it = game::equipped_item(inv, *eq, sl);
                                    if (!game::item_valid(it)) continue;
                                    ++wornBodies;
                                    if (ask(CondAtomKind::Worn, pe, 0, game::item_row(it), v) && v >= 1)
                                        ++wornSeen;
                                }
                            }
                            for (std::uint8_t f = 0; f < game::kFactionCount; ++f)
                                if (ask(CondAtomKind::Faction, pe, f, 0, v) && v == 1) ++fac[f];
                            for (std::uint8_t t = 0; t < 2; ++t)
                                if (ask(CondAtomKind::Room, pe, t, 0, v) && v == 1) ++room[t];
                            for (game::VerbId vb = 0; vb < game::kVerbCount; ++vb)
                                if (ask(CondAtomKind::Offers, pe, vb, 0, v) && v == 1) ++offers[vb];
                            for (std::uint8_t ph = 0; ph < 4; ++ph)
                                if (ask(CondAtomKind::Samosbor, pe, ph, 0, v) && v == 1) ++phase[ph];
                            if (ask(CondAtomKind::Relation, pe, 0, 0, v))
                                ++relB[v <= -50 ? 0 : v < 0 ? 1 : v == 0 ? 2 : v < 50 ? 3 : 4];
                            else
                                ++relNo;
                            for (int d = 0; d < 5; ++d)
                                if (ask(CondAtomKind::Deed, pe, kDeedVerbs[d], 0, v) && v > 0) {
                                    ++deedBodies[d];
                                    deedSum[d] += static_cast<std::uint32_t>(v);
                                }
                        }
                        std::uint32_t tagRooms[2] = {};
                        for (std::size_t i = 1; i <= floorRooms.size(); ++i)
                            for (int t = 0; t < 2; ++t)
                                if ((floorRooms.room_tags(static_cast<game::RoomId>(i)) >> t & 1u) != 0)
                                    ++tagRooms[t];
                        std::fprintf(stderr,
                                     "[атомы] этаж %d, тел %u: уровень сред %.1f макс %u; перков %u; "
                                     "надетых ячеек %u, атом worn видит %u; в гермо %u (комнат %u), "
                                     "в гнезде %u (комнат %u); "
                                     "фаза самосбора idle/warning/active/aftermath %u/%u/%u/%u\n",
                                     currentFloor, bodies,
                                     bodies ? static_cast<double>(levelSum) / bodies : 0.0, levelMax,
                                     perks, wornBodies, wornSeen, room[0], tagRooms[0], room[1],
                                     tagRooms[1], phase[0],
                                     phase[1], phase[2], phase[3]);
                        std::fprintf(stderr, "[атомы] фракции:");
                        for (std::size_t f = 0; f < game::kFactionCount; ++f)
                            std::fprintf(stderr, " %s %u", game::faction_name(static_cast<game::Faction>(f)), fac[f]);
                        std::fprintf(stderr, "; комнаты дают:");
                        for (game::VerbId vb = 0; vb < game::kVerbCount; ++vb)
                            if (offers[vb] != 0)
                                std::fprintf(stderr, " %s %u", game::kVerbIds[vb], offers[vb]);
                        std::fprintf(stderr,
                                     "\n[атомы] отношение носителя к телу ≤-50/<0/0/<50/≥50: "
                                     "%u/%u/%u/%u/%u, без записи %u; деяний в летописи (тел/фактов):",
                                     relB[0], relB[1], relB[2], relB[3], relB[4], relNo);
                        for (int d = 0; d < 5; ++d)
                            std::fprintf(stderr, " %s %u/%u", game::kVerbIds[kDeedVerbs[d]],
                                         deedBodies[d], deedSum[d]);
                        std::fprintf(stderr, " (мир помнит %u фактов)\n", chron.live());
                        constexpr CellType kMediumMats[] = {
                            material_row("water"), material_row("urine"), material_row("blood"),
                            material_row("acid"),  material_row("smoke"), material_row("toxic_gas")};
                        std::uint32_t touch[6] = {}, whole[6] = {};
                        for (auto pe : reg.view<game::NpcRef, Transform>()) {
                            if (reg.get<Transform>(pe).layer != activeLayer) continue;
                            for (int m = 0; m < 6; ++m) {
                                std::int32_t v = 0;
                                game::CondAtom a;
                                a.kind = CondAtomKind::Medium;
                                a.arg = static_cast<std::uint8_t>(kMediumMats[m]);
                                if (!game::body_answer(condView.body, a, pe, game::kInvalidItem, v)) continue;
                                if (v >= 1) ++touch[m];
                                if (v >= 3) ++whole[m];
                            }
                        }
                        std::fprintf(stderr,
                                     "[атомы] среда у тел (касается/целиком): вода %u/%u, моча %u/%u, "
                                     "кровь %u/%u, кислота %u/%u, дым %u/%u, газ %u/%u\n",
                                     touch[0], whole[0], touch[1], whole[1], touch[2], whole[2],
                                     touch[3], whole[3], touch[4], whole[4], touch[5], whole[5]);
                        game::PerkId swim = game::kNoPerk;
                        for (game::PerkId p = 0; p < game::kPerkCount; ++p)
                            if (std::strcmp(game::kPerkIds[p], "swimmer_1") == 0) swim = p;
                        game::RpgStats* prs = reg.try_get<game::RpgStats>(player);
                        if (swim != game::kNoPerk && prs != nullptr) {
                            game::CondAtom wa;
                            wa.kind = CondAtomKind::Medium;
                            wa.arg = static_cast<std::uint8_t>(material_row("water"));
                            const game::RpgStats keep = *prs;
                            prs->perks[swim >> 5] |= 1u << (swim & 31u);
                            std::int32_t dry = 0, wet = 0;
                            (void)game::body_answer(condView.body, wa, player, game::kInvalidItem, dry);
                            const float vDry = game::body_quantity(reg, player, game::Quantity::Speed, simTick);
                            std::vector<std::uint32_t> dirty;
                            const vec3 at = reg.get<Transform>(player).pos;
                            const GravityFrame gfUp = steer_frame_of(&activeWorld.gravity());
                            int poured = 0;
                            for (int lift = 0; lift < 4; ++lift) {
                                vec3 p = at;
                                const float d = 0.5f * static_cast<float>(lift * gfUp.upSign);
                                if (gfUp.axis == 0) p.x += d;
                                else if (gfUp.axis == 1) p.y += d;
                                else p.z += d;
                                poured += giga::pour_matter(activeWorld, p, material_row("water"), 512, dirty);
                            }
                            (void)game::body_answer(condView.body, wa, player, game::kInvalidItem, wet);
                            const float vWet = game::body_quantity(reg, player, game::Quantity::Speed, simTick);
                            *prs = keep;
                            const float vWetNoPerk =
                                game::body_quantity(reg, player, game::Quantity::Speed, simTick);
                            std::fprintf(stderr,
                                         "[атомы] СТЕНД вода к носителю: налито %d атомов; выборок в воде "
                                         "%d → %d; множитель скорости с перком swimmer_1 %.3f → %.3f, без "
                                         "перка в воде %.3f\n",
                                         poured, dry, wet, static_cast<double>(vDry),
                                         static_cast<double>(vWet), static_cast<double>(vWetNoPerk));
                        }
                        game::CondAtom la;
                        la.kind = CondAtomKind::Light;
                        std::uint32_t lightBin[4] = {}, lightBodies = 0, oracleSame = 0,
                                      oracleBrighter = 0, oracleDarker = 0, litLamps = 0,
                                      handLitBodies = 0;
                        float handSum = 0.0f;
                        std::int64_t lightSum = 0;
                        std::int32_t lightMax = 0;
                        double lightAskUs = 0.0, lightAskMaxUs = 0.0;
                        for (std::size_t i = 0; i < g_lampTable.lamps.size(); ++i)
                            if (g_lampTable.lamps[i].radiusM > 0.0f && g_lampTable.level[i] > 0.0f) ++litLamps;
                        std::uint32_t propSlots = 0, propSame = 0, clusterSame = 0;
                        for (auto le : reg.view<const Transform, const game::PropLight, const game::StaticPropTag>()) {
                            const game::PropLight& pl = reg.get<const game::PropLight>(le);
                            if (reg.get<const Transform>(le).layer != activeLayer || pl.slot >= g_lampTable.level.size())
                                continue;
                            ++propSlots;
                            if (g_lampTable.level[pl.slot] == pl.intensity) ++propSame;
                        }
                        for (std::size_t i = 0; i < g_bakedLightSlots.size(); ++i)
                            if (g_bakedLightSlots[i] < g_lampTable.level.size() &&
                                g_lampTable.level[g_bakedLightSlots[i]] == g_bakedFloorLights[i].intensity)
                                ++clusterSame;
                        std::fprintf(stderr,
                                     "[атомы] яркость слота = яркости источника (рендер видит то же): "
                                     "навесов %u из %u, кластеров материала %u из %zu\n",
                                     propSame, propSlots, clusterSame, g_bakedLightSlots.size());
                        for (auto pe : reg.view<game::NpcRef, Transform>()) {
                            const vec3 at = reg.get<Transform>(pe).pos;
                            std::int32_t v = 0;
                            const auto askT0 = std::chrono::steady_clock::now();
                            const bool answered = game::body_answer(condView.body, la, pe, game::kInvalidItem, v);
                            const double askUs = std::chrono::duration<double, std::micro>(
                                                     std::chrono::steady_clock::now() - askT0).count();
                            lightAskUs += askUs;
                            lightAskMaxUs = std::max(lightAskMaxUs, askUs);
                            if (!answered) continue;
                            ++lightBodies;
                            ++lightBin[v == 0 ? 0 : v < 25 ? 1 : v < 100 ? 2 : 3];
                            lightSum += v;
                            lightMax = std::max(lightMax, v);
                            float ray = 0.0f;
                            for (std::size_t i = 0; i < g_lampTable.lamps.size(); ++i) {
                                const float part =
                                    game::lamp_light_at(g_lampTable.lamps[i], g_lampTable.level[i], at);
                                const vec3 from = g_lampTable.lamps[i].pos;
                                if (part > 0.0f &&
                                    game::light_ray_passes(activeWorld.grid(), from,
                                                           from + wrap_delta3(from, at, kWorldExtent)))
                                    ray += part;
                            }
                            float hand = 0.0f;
                            for (const game::HandLamp& h : g_lampTable.hands) {
                                const float part = game::hand_lamp_light_at(h, at);
                                if (part > 0.0f &&
                                    game::light_ray_passes(activeWorld.grid(), h.pos,
                                                           h.pos + wrap_delta3(h.pos, at, kWorldExtent)))
                                    hand += part;
                            }
                            if (hand * 100.0f >= 0.5f) ++handLitBodies;
                            handSum += hand;
                            ray += hand;
                            const std::int32_t rv = static_cast<std::int32_t>(std::lround(ray * 100.0f));
                            if (std::abs(rv - v) <= 1) ++oracleSame;
                            else if (v > rv) ++oracleBrighter;
                            else ++oracleDarker;
                        }
                        std::fprintf(stderr,
                                     "[атомы] свет у тел (сотые): тел %u, во тьме %u, 1–24 %u, 25–99 %u, "
                                     "≥100 %u; среднее %.1f, макс %d; ламп горит %u из %zu слотов; "
                                     "ответ сред %.1f макс %.1f мкс; оракул (все лампы лучом): совпало %u, "
                                     "светлее оракула %u, темнее %u\n",
                                     lightBodies, lightBin[0], lightBin[1], lightBin[2], lightBin[3],
                                     lightBodies ? static_cast<double>(lightSum) / lightBodies : 0.0,
                                     lightMax, litLamps, g_lampTable.lamps.size(),
                                     lightBodies ? lightAskUs / lightBodies : 0.0, lightAskMaxUs, oracleSame,
                                     oracleBrighter, oracleDarker);
                        std::fprintf(stderr,
                                     "[атомы] фонари в руках: горит %zu; тел, которым светит чужой или свой "
                                     "фонарь, %u из %u, сумма их доли %.0f сотых\n",
                                     g_lampTable.hands.size(), handLitBodies, lightBodies,
                                     static_cast<double>(handSum * 100.0f));
                        std::size_t near = g_lampTable.lamps.size();
                        float nearD = kWorldExtent;
                        const vec3 me = reg.get<Transform>(player).pos;
                        for (std::size_t i = 0; i < g_lampTable.lamps.size(); ++i) {
                            if (!(g_lampTable.lamps[i].radiusM > 0.0f) || g_lampTable.level[i] <= 0.0f) continue;
                            const float d = length(wrap_delta3(me, g_lampTable.lamps[i].pos, kWorldExtent));
                            if (d < nearD) nearD = d, near = i;
                        }
                        if (near < g_lampTable.lamps.size()) {
                            const GravityFrame gfL = steer_frame_of(&activeWorld.gravity());
                            vec3 under = g_lampTable.lamps[near].pos;
                            const float drop = -1.5f * static_cast<float>(gfL.upSign);
                            if (gfL.axis == 0) under.x += drop;
                            else if (gfL.axis == 1) under.y += drop;
                            else under.z += drop;
                            Transform& ptr = reg.get<Transform>(player);
                            const vec3 keepPos = ptr.pos;
                            ptr.pos = under;
                            std::int32_t lit = 0, dark = 0, back = 0;
                            (void)game::body_answer(condView.body, la, player, game::kInvalidItem, lit);
                            const float keepLevel = g_lampTable.level[near];
                            const float share =
                                game::lamp_light_at(g_lampTable.lamps[near], keepLevel, under) * 100.0f;
                            g_lampTable.level[near] = 0.0f;
                            (void)game::body_answer(condView.body, la, player, game::kInvalidItem, dark);
                            game::lamp_levels_step(reg, activeLayer, g_lampTable,
                                                   nav.network(), simTick);
                            (void)game::body_answer(condView.body, la, player, game::kInvalidItem, back);
                            ptr.pos = keepPos;
                            std::fprintf(stderr,
                                         "[атомы] СТЕНД свет: носитель в 1,5 м под ближней лампой (слот %zu, "
                                         "яркость %.2f, R %.1f м, была в %.1f м): свет %d; лампа погашена — %d "
                                         "(доля лампы %.0f); проход яркости вернул — %d\n",
                                         near, static_cast<double>(keepLevel),
                                         static_cast<double>(g_lampTable.lamps[near].radiusM),
                                         static_cast<double>(nearD), lit, dark, static_cast<double>(share),
                                         back);
                        }
                        game::ItemId torch = game::kInvalidItem;
                        for (const game::ItemId id : game::item_rows())
                            if (game::item_lights(id)) { torch = id; break; }
                        Entity mate = entt::null;
                        for (auto pe : reg.view<game::NpcRef, Transform>())
                            if (pe != player && reg.get<Transform>(pe).layer == activeLayer) { mate = pe; break; }
                        const game::NpcRef* pref = reg.try_get<game::NpcRef>(player);
                        if (torch != game::kInvalidItem && mate != entt::null && pref != nullptr &&
                            reg.all_of<game::Equipped, Look>(player)) {
                            const GravityFrame gfH = steer_frame_of(&activeWorld.gravity());
                            game::Inventory& inv = pool.inventory(pref->id);
                            game::Equipped& eq = reg.get<game::Equipped>(player);
                            Look& look = reg.get<Look>(player);
                            Transform& mtr = reg.get<Transform>(mate);
                            const game::Inventory keepInv = inv;
                            const game::Equipped keepEq = eq;
                            const vec3 keepLook = look.dir, keepMate = mtr.pos;
                            const vec3 torchMe = reg.get<Transform>(player).pos;
                            const AABB* pbox = reg.try_get<const AABB>(player);
                            const vec3 eye = pbox ? game::body_eye(torchMe, pbox->half, gfH) : torchMe;
                            const int tanAxes[2] = {gfH.tanA, gfH.tanB};
                            vec3 dir{0.0f, 0.0f, 0.0f};
                            for (int k = 0; k < 4 && dir.x == 0.0f && dir.y == 0.0f && dir.z == 0.0f; ++k) {
                                vec3 d{0.0f, 0.0f, 0.0f};
                                float* c[3] = {&d.x, &d.y, &d.z};
                                *c[tanAxes[k / 2]] = (k % 2) ? -1.0f : 1.0f;
                                if (game::light_ray_passes(activeWorld.grid(), eye, eye + d * 3.5f)) dir = d;
                            }
                            int slot = -1;
                            for (int i = 0; i < game::kInvSlots && slot < 0; ++i)
                                if (inv.slots[i].item == game::kInvalidItem) slot = i;
                            if (slot >= 0 && length(dir) > 0.5f) {
                                inv.slots[slot] = game::ItemSlot{torch, 1};
                                const bool held = game::equip_hand(inv, eq, static_cast<std::uint8_t>(slot), true);
                                eq.off = 0;
                                mtr.pos = wrap_pos(torchMe + dir * 3.0f, kWorldExtent);
                                look.dir = dir;
                                std::int32_t dark = 0, lit = 0, off = 0, away = 0, self = 0;
                                const std::size_t handsBefore = g_lampTable.hands.size();
                                g_lampTable.hands.clear();
                                (void)game::body_answer(condView.body, la, mate, game::kInvalidItem, dark);
                                game::equip_lamps_step(reg, pool, activeLayer, gfH, g_lampTable.hands);
                                float share = 0.0f;
                                for (const game::HandLamp& h : g_lampTable.hands)
                                    share += game::hand_lamp_light_at(h, mtr.pos);
                                const std::size_t handsOn = g_lampTable.hands.size();
                                (void)game::body_answer(condView.body, la, mate, game::kInvalidItem, lit);
                                (void)game::body_answer(condView.body, la, player, game::kInvalidItem, self);
                                eq.off = game::hand_bit(true);
                                game::equip_lamps_step(reg, pool, activeLayer, gfH, g_lampTable.hands);
                                (void)game::body_answer(condView.body, la, mate, game::kInvalidItem, off);
                                eq.off = 0;
                                look.dir = dir * -1.0f;
                                game::equip_lamps_step(reg, pool, activeLayer, gfH, g_lampTable.hands);
                                (void)game::body_answer(condView.body, la, mate, game::kInvalidItem, away);
                                std::fprintf(stderr,
                                             "[атомы] СТЕНД фонарь: тело в 3 м перед носителем (в руке %d, "
                                             "фонарей было %zu, стало %zu): без фонарей %d; фонарь горит — %d "
                                             "(доля фонаря %.0f); выключен — %d; носитель отвернулся — %d; "
                                             "свет самого носителя %d\n",
                                             held ? 1 : 0, handsBefore, handsOn, dark, lit,
                                             static_cast<double>(share * 100.0f), off, away, self);
                            }
                            inv = keepInv;
                            eq = keepEq;
                            look.dir = keepLook;
                            mtr.pos = keepMate;
                            game::equip_lamps_step(reg, pool, activeLayer, gfH, g_lampTable.hands);
                        }
                    } else if (shotAction == "perki" && shotFramesSeen >= 450) {
                        const game::PerkId mark = [] {
                            for (game::PerkId p = 0; p < game::kPerkCount; ++p)
                                if (game::kPerkTable[p].need != game::kNoCond) return p;
                            return game::kNoPerk;
                        }();
                        const auto agi = [&](Entity e) {
                            return reg.get<game::RpgStats>(e)
                                .attr[static_cast<std::size_t>(game::Attr::Agi)];
                        };
                        if (!shotActionConsumed && mark == game::kNoPerk) {
                            std::fprintf(stderr, "[перки] ПРИБОР: в perks.csv нет перка с условием\n");
                            shotActionConsumed = true;
                            shotLetopisPrinted = true;
                        } else if (!shotActionConsumed) {
                            const game::CondId need = game::kPerkTable[mark].need;
                            for (auto pe : reg.view<game::NpcRef, game::RpgStats, Transform>()) {
                                if (reg.get<Transform>(pe).layer != activeLayer) continue;
                                if (reg.any_of<game::Dead, game::Corpse>(pe) || pe == player) continue;
                                const game::RpgStats& rs = reg.get<game::RpgStats>(pe);
                                if (game::has_perk(rs, mark) || game::perk_points(rs) != 0 ||
                                    game::pick_perk(rs, 0u, game::perk_free_mask()) !=
                                        game::kNoPerk)
                                    continue;
                                const int k = game::cond_eval({.view = &condView, .self = pe}, need) ? 0 : 1;
                                if (shotPerkiBody[k] == entt::null) shotPerkiBody[k] = pe;
                            }
                            for (int k = 0; k < 2; ++k) {
                                const Entity pe = shotPerkiBody[k];
                                if (pe == entt::null) continue;
                                const game::RpgStats& rs = reg.get<game::RpgStats>(pe);
                                shotPerkiLevel[k] = rs.level;
                                const int target = (rs.level / game::kPerkEveryLevels + 1) *
                                                   game::kPerkEveryLevels;
                                std::uint64_t xp = 0;
                                for (int lv = rs.level + 1; lv <= target; ++lv)
                                    xp += game::xp_for_level(static_cast<std::uint8_t>(lv));
                                xp -= rs.xp;
                                game::deed_publish(bus, game::kVerbWork, pe, game::kInvalidHandle,
                                                   reg.get<Transform>(pe).pos, simTick,
                                                   static_cast<std::uint32_t>(xp));
                            }
                            shotActionConsumed = true;
                        } else if (shotActionConsumed && !shotLetopisPrinted &&
                                   shotFramesSeen >= 460) {
                            shotLetopisPrinted = true;
                            for (int k = 0; k < 2; ++k) {
                                const Entity pe = shotPerkiBody[k];
                                if (pe == entt::null || !reg.valid(pe)) {
                                    std::fprintf(stderr, "[перки] ПРИБОР: тела «условие %s» нет\n",
                                                 k == 0 ? "истинно" : "ложно");
                                    continue;
                                }
                                const game::RpgStats& rs = reg.get<game::RpgStats>(pe);
                                const bool holds = game::cond_eval(
                                    {.view = &condView, .self = pe}, game::kPerkTable[mark].need);
                                const bool taken = game::has_perk(rs, mark);
                                const bool allowed = game::perk_in(
                                    game::perks_allowed({.view = &condView, .self = pe}), mark);
                                std::fprintf(stderr,
                                             "[перки] ПРИБОР: до трат условие %s %s; уровень %u → %u, "
                                             "ловкость после трат %u, условие %s, в маске %s, перк %s %s — %s, "
                                             "очков не потрачено %u\n",
                                             game::kCondIds[game::kPerkTable[mark].need],
                                             k == 0 ? "истинно" : "ложно",
                                             static_cast<unsigned>(shotPerkiLevel[k]),
                                             static_cast<unsigned>(rs.level),
                                             static_cast<unsigned>(agi(pe)),
                                             holds ? "истинно" : "ложно", allowed ? "да" : "нет",
                                             game::kPerkIds[mark], taken ? "взят" : "не взят",
                                             allowed == holds && (!taken || holds) ? "совпадает"
                                                                                   : "РАСХОЖДЕНИЕ",
                                             game::perk_points(rs));
                            }
                        }
                    } else if (!shotActionConsumed && shotAction == "nuzhdy" &&
                               shotFramesSeen >= 450) {
                        std::uint32_t roomsWith[game::kVerbCount] = {};
                        std::int64_t sumDecl[game::kVerbCount] = {};
                        std::int64_t sumSup[game::kVerbCount] = {};
                        std::int32_t maxOff[game::kVerbCount] = {};
                        for (std::size_t i = 1; i <= floorRooms.size(); ++i) {
                            const game::RoomId rid = static_cast<game::RoomId>(i);
                            const auto decl = floorRooms.room_declared(rid);
                            const auto sup = floorRooms.room_supply(rid);
                            for (std::size_t v = 0; v < game::kVerbCount; ++v) {
                                const std::int32_t off =
                                    static_cast<std::int32_t>(decl[v]) +
                                    sup[v];
                                if (off <= 0) continue;
                                ++roomsWith[v];
                                sumDecl[v] += decl[v];
                                sumSup[v] += sup[v];
                                if (off > maxOff[v]) maxOff[v] = off;
                            }
                        }
                        std::uint32_t wanters[game::kVerbCount] = {};
                        std::int64_t sumDem[game::kVerbCount] = {};
                        std::uint32_t topHere[game::kVerbCount] = {};
                        std::uint32_t crowd = 0, hereBest = 0, remote = 0;
                        std::uint32_t inCorridor = 0, wantsNothing = 0;
                        double barFood = 0.0, barWater = 0.0, barSleep = 0.0;
                        double barPee = 0.0, barPoo = 0.0;
                        for (auto [e, nr, tr] :
                             reg.view<const game::NpcRef, const Transform>()
                                 .each()) {
                            if (tr.layer != activeLayer) continue;
                            if (game::decider_of(reg, e) !=
                                game::Decider::Resident)
                                continue;
                            if (!pool.valid(nr.id)) continue;
                            ++crowd;
                            const game::Needs row =
                                game::needs_row_for(pool, nr.id);
                            barFood += row.food;
                            barWater += row.water;
                            barSleep += row.sleep;
                            barPee += row.pee;
                            barPoo += row.poo;
                            game::DemandE3 demand[game::kVerbCount];
                            game::body_demand(row, static_cast<float>(pool.hp(nr.id)),
                                              static_cast<float>(pool.max_hp(nr.id)),
                                              demand);
                            bool any = false;
                            for (std::size_t v = 0; v < game::kVerbCount; ++v) {
                                if (demand[v] <= 0) continue;
                                // «Шататься» хочется всегда (пол спроса в verbs.csv): с ним «хочет хоть что-то» было бы тождеством
                                if (v != game::kVerbWander) any = true;
                                ++wanters[v];
                                sumDem[v] += demand[v];
                            }
                            if (!any) ++wantsNothing;
                            const int cx = giga::wrap_macro(static_cast<int>(
                                std::floor(tr.pos.x / giga::kCellSize)));
                            const int cy = giga::wrap_macro(static_cast<int>(
                                std::floor(tr.pos.y / giga::kCellSize)));
                            const int cz = giga::wrap_macro(static_cast<int>(
                                std::floor(tr.pos.z / giga::kCellSize)));
                            const game::RoomId hrid =
                                game::room_at(floorRooms, cx, cy, cz);
                            if (hrid == game::kNoRoom) {
                                ++inCorridor;
                            } else {
                                game::VerbId hv =
                                    static_cast<game::VerbId>(game::kVerbCount);
                                game::place_interest(floorRooms, hrid, demand,
                                                     &hv);
                                if (hv < game::kVerbCount) ++topHere[hv];
                            }
                            if (game::place_pick(floorRooms, demand, cx, cy, cz)
                                    .room == game::kNoRoom)
                                ++hereBest;
                            else
                                ++remote;
                        }
                        const double inv =
                            crowd > 0 ? 1.0 / static_cast<double>(crowd) : 0.0;
                        std::fprintf(stderr,
                                     "[nuzhdy] floor=%d crowd=%u bars food=%.1f "
                                     "water=%.1f sleep=%.1f pee=%.1f poo=%.1f | "
                                     "underfoot_best=%u remote_better=%u "
                                     "corridor=%u wants_nothing=%u\n",
                                     currentFloor, crowd, barFood * inv,
                                     barWater * inv, barSleep * inv,
                                     barPee * inv, barPoo * inv, hereBest,
                                     remote, inCorridor, wantsNothing);
                        for (std::size_t v = 0; v < game::kVerbCount; ++v) {
                            if (roomsWith[v] == 0 && wanters[v] == 0) continue;
                            std::fprintf(
                                stderr,
                                "[nuzhdy] %-12s предл: комнат=%u Σобъявл=%lld "
                                "Σоснащ=%lld max=%d | спрос: тел=%u Σ=%lld | "
                                "под ногами лучший глагол у %u тел\n",
                                game::kVerbIds[v], roomsWith[v],
                                static_cast<long long>(sumDecl[v]),
                                static_cast<long long>(sumSup[v]), maxOff[v],
                                wanters[v],
                                static_cast<long long>(sumDem[v]), topHere[v]);
                        }
                        std::uint32_t aged = 0;
                        for (auto [e, nr, tr] :
                             reg.view<const game::NpcRef, const Transform>()
                                 .each()) {
                            if (tr.layer != activeLayer) continue;
                            if (game::decider_of(reg, e) !=
                                game::Decider::Resident)
                                continue;
                            if (!pool.valid(nr.id)) continue;
                            game::Needs& row = pool.needs(nr.id);
                            if (row.seeded == 0) continue;
                            game::needs_advance(
                                row, 300.0f,
                                game::NeedsFlow{game::body_upkeep(reg, e, simTick)});
                            ++aged;
                        }
                        std::fprintf(stderr,
                                     "[nuzhdy] состарено тел: %u на 300 с "
                                     "настоящего клока\n",
                                     aged);
                        shotActionConsumed = true;
                    } else if (shotAction == "utolenie" && reg.valid(player) &&
                               shotFramesSeen >= 450) {
                        static int utolStage = 0;
                        const auto* nrH = reg.try_get<game::NpcRef>(player);
                        if (nrH != nullptr && pool.valid(nrH->id)) {
                            game::Needs& hn = pool.needs(nrH->id);
                            game::Inventory& hb = pool.inventory(nrH->id);
                            const bool open =
                                game::serve_holding(reg, player, simTick);
                            if (utolStage == 0) {
                                game::ItemId drink = game::kInvalidItem;
                                for (const game::ItemId i : game::item_rows())
                                    if (drink == game::kInvalidItem &&
                                        game::serve_item_verb(i) == game::kVerbDrink)
                                        drink = i;
                                for (int k = 0; k < game::kInvSlots; ++k)
                                    if (hb.slots[k].item == game::kInvalidItem) {
                                        hb.slots[k] = game::ItemSlot{drink, 1};
                                        break;
                                    }
                                hn.water = 30.0f;
                                hn.pee = 60.0f;
                                hn.poo = 20.0f;
                                useItemWanted = drink;
                                std::fprintf(stderr,
                                             "[utolenie] шаг 1: «Использовать» %s "
                                             "— вода %.1f, tick %llu\n",
                                             game::item_name(drink),
                                             static_cast<double>(hn.water),
                                             static_cast<unsigned long long>(simTick));
                                utolStage = 1;
                            } else if (utolStage == 1 && open) {
                                std::fprintf(stderr,
                                             "[utolenie] окно открыто — вода %.2f "
                                             "(течёт квантами), tick %llu\n",
                                             static_cast<double>(hn.water),
                                             static_cast<unsigned long long>(simTick));
                                utolStage = 2;
                            } else if (utolStage == 2 && !open) {
                                std::fprintf(stderr,
                                             "[utolenie] окно закрыто — вода %.1f, "
                                             "pee %.1f, tick %llu\n",
                                             static_cast<double>(hn.water),
                                             static_cast<double>(hn.pee),
                                             static_cast<unsigned long long>(simTick));
                                std::fprintf(stderr,
                                             "[utolenie] шаг 2: P — pee %.1f poo "
                                             "%.1f\n",
                                             static_cast<double>(hn.pee),
                                             static_cast<double>(hn.poo));
                                reliefWanted = true;
                                utolStage = 3;
                            } else if (utolStage == 3 && open) {
                                std::fprintf(stderr,
                                             "[utolenie] окно облегчения открыто — "
                                             "pee %.1f poo %.1f, tick %llu\n",
                                             static_cast<double>(hn.pee),
                                             static_cast<double>(hn.poo),
                                             static_cast<unsigned long long>(simTick));
                                utolStage = 4;
                            } else if (utolStage == 4 && !open) {
                                std::fprintf(stderr,
                                             "[utolenie] окно облегчения закрыто — "
                                             "pee %.1f poo %.1f, tick %llu\n",
                                             static_cast<double>(hn.pee),
                                             static_cast<double>(hn.poo),
                                             static_cast<unsigned long long>(simTick));
                                utolStage = 5;
                            }
                            if (utolStage >= 3 && utolStage <= 5) {
                                if (simTick % 125u == 0u) {
                                    World& uw = stack.layer(activeLayer);
                                    const vec3 up = reg.get<Transform>(player).pos;
                                    const int ux = static_cast<int>(
                                        std::floor(up.x / kCellSize));
                                    const int uy = static_cast<int>(
                                        std::floor(up.y / kCellSize));
                                    const int uz = static_cast<int>(
                                        std::floor(up.z / kCellSize));
                                    int atoms = 0, lowZ = 1 << 20;
                                    for (int dz = -4; dz <= 4; ++dz)
                                        for (int dy = -4; dy <= 4; ++dy)
                                            for (int dx = -4; dx <= 4; ++dx) {
                                                const int cx = wrap_macro(ux + dx);
                                                const int cy = wrap_macro(uy + dy);
                                                const int cz = wrap_macro(uz + dz);
                                                for (int b = 0; b < kSubDim * kSubDim * kSubDim; ++b) {
                                                    const int sx = b % kSubDim;
                                                    const int sy = (b / kSubDim) % kSubDim;
                                                    const int sz = b / (kSubDim * kSubDim);
                                                    if (sub_material_at(uw, cx, cy, cz, sx, sy, sz) != material_row("urine"))
                                                        continue;
                                                    ++atoms;
                                                    if (uz + dz < lowZ) lowZ = uz + dz;
                                                }
                                            }
                                    std::fprintf(stderr,
                                                 "[utolenie] моча вокруг тела: атомов %d, "
                                                 "нижняя клетка z %d (тело z %d), tick %llu\n",
                                                 atoms, atoms > 0 ? lowZ : -1, uz,
                                                 static_cast<unsigned long long>(simTick));
                                }
                            }
                        }
                    } else if (shotAction == "letopis" && reg.valid(player)) {
                        const vec3 me = reg.get<Transform>(player).pos;
                        if (!shotActionConsumed && shotFramesSeen >= 30) {
                            Entity actor = entt::null;
                            game::NpcHandle victim = game::kInvalidHandle;
                            float best = 1e30f;
                            auto view = reg.view<const game::NpcRef,
                                                 const Transform>();
                            for (auto a : view) {
                                const Transform& ta =
                                    view.get<const Transform>(a);
                                if (ta.layer != activeLayer) continue;
                                for (auto b : view) {
                                    if (b == a) continue;
                                    const Transform& tb =
                                        view.get<const Transform>(b);
                                    if (tb.layer != activeLayer) continue;
                                    const float d2 = wrap_dist2(ta.pos, tb.pos,
                                                                kWorldExtent);
                                    if (d2 < best) {
                                        best = d2;
                                        actor = a;
                                        const game::NpcRef& vr =
                                            view.get<const game::NpcRef>(b);
                                        victim = game::npc_handle(vr.id, vr.gen);
                                    }
                                }
                            }
                            if (actor != entt::null && best <= 100.0f) {
                                game::deed_publish(
                                    bus, game::kVerbStrike, actor, victim,
                                    reg.get<Transform>(actor).pos, simTick);
                                std::fprintf(stderr,
                                             "[letopis] deed strike published; "
                                             "nearest witness %.1f m away\n",
                                             std::sqrt(best));
                                shotActionConsumed = true;
                            } else {
                                std::fprintf(stderr,
                                             "[letopis] НЕТ ПАРЫ в слышимости "
                                             "(ближайшая %.1f м) — прибор "
                                             "молчит честно\n",
                                             std::sqrt(best));
                                shotActionConsumed = true;
                            }
                        } else if (shotActionConsumed && !shotLetopisPrinted &&
                                   shotFramesSeen >= 45) {
                            shotLetopisPrinted = true;
                            const game::RoomId rid = game::room_at(
                                floorRooms, static_cast<int>(me.x / kCellSize),
                                static_cast<int>(me.y / kCellSize),
                                static_cast<int>(me.z / kCellSize));
                            const game::Fact* newest = nullptr;
                            const std::uint32_t world = game::chronicle_recent(
                                chron, game::kVerbStrike, simTick, &newest);
                            char line[160] = "—";
                            if (newest != nullptr)
                                game::fact_line(*newest, pool, simTick, line,
                                                sizeof(line));
                            std::fprintf(
                                stderr,
                                "[letopis] live=%u forgotten=%u cam_room=%u "
                                "near=%u near_strike=%u world_strike=%u | %s\n",
                                chron.live(), chron.forgotten(),
                                static_cast<unsigned>(rid),
                                game::chronicle_near(
                                    chron,
                                    static_cast<std::int16_t>(currentFloor),
                                    rid, simTick),
                                game::chronicle_near_kind(
                                    chron,
                                    static_cast<std::int16_t>(currentFloor),
                                    rid, game::kVerbStrike, simTick),
                                world, line);
                        }
                    } else if (!shotActionConsumed &&
                               (shotAction == "save" || shotAction == "load") &&
                               shotRideDone >= shotRide &&
                               shotFramesSeen >= 30) {
                        if (shotAction == "save") {
                            saveWanted = true;
                            shotActionConsumed = true;
                        } else {
                            // F9 отменяет бейк сам ([game/rebake.h]) — ждать
                            // нечего, loadWanted не застревает.
                            loadWanted = true;
                            shotActionConsumed = true;
                        }
                    }
                }
                // до serve_step: заявку боя деяние обязано увидеть в том же тике, иначе тело ест и дерётся разом
                game::ai_fight_step(reg, pool, activeLayer, simTick, &nav.zones(),
                                    &activeWorld.gravity(), &activeWorld.grid());
                const auto profPatrolT0 = prof_now();
                patrolTick = game::ai_patrol_step(
                    reg, nav.zones(), activeLayer, &activeWorld.gravity(),
                    simTick, &activeWorld.grid());
                prof_add(kProfPatrol, profPatrolT0);
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Patrol, steerProbe);
                const auto profServeT0 = prof_now();
                serveTick = game::ServeTick{};
                game::serve_step(game::ServeCtx{reg, pool, floorRooms, &bus,
                                                simTick, &stack.layer(activeLayer),
                                                &excretedCells},
                                 activeLayer, serveTick);
                if (deedBody != entt::null &&
                    (!reg.valid(deedBody) || deedBody != player))
                    deedBody = entt::null;
                if (deedBody != entt::null &&
                    !game::serve_holding(reg, deedBody, simTick)) {
                    const auto* da = reg.try_get<game::Acting>(deedBody);
                    const std::uint8_t ap =
                        da != nullptr
                            ? game::act_slot(*da, game::ActSlot::Body).applied
                            : 0u;
                    if (ap == 0u) {
                        std::snprintf(deedNote, sizeof deedNote, "ПРЕРВАНО");
                        deedNoteAt = simTick;
                        std::fprintf(stderr, "[deed] прервано\n");
                    } else {
                        std::fprintf(stderr, "[deed] свершилось\n");
                    }
                    deedBody = entt::null;
                }
                if (deedBody == entt::null && reg.valid(player) &&
                    game::serve_holding(reg, player, simTick))
                    deedBody = player;
                prof_add(kProfServe, profServeT0);
                const auto profPlaceT0 = prof_now();
                placeTick = game::place_errand_step(
                    reg, pool, floorRooms, activeLayer,
                    simNow, simTick, &activeWorld.gravity(), &nav.zones(),
                    &serveTick, &bus, &activeWorld.grid());
                game::place_window_add(hodWindow, placeTick);
                prof_add(kProfPlace, profPlaceT0);
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Errand, steerProbe);
                const auto profWanderT0 = prof_now();
                wanderTick = game::wander_step(
                    reg, stack.layer(activeLayer).grid(), pool, nav.zones(),
                    activeLayer, simTick, &activeWorld.gravity());
                prof_add(kProfWander, profWanderT0);
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Walk, steerProbe);

                const auto profGuideT0 = prof_now();
                guideTick = game::guide_step(reg, nav.zones(), activeLayer,
                                             simTick, &activeWorld.gravity(),
                                             &activeWorld.grid());
                prof_add(kProfGuide, profGuideT0);
                g_edgeHeld += guideTick.edge;
                g_edgeLegs += wanderTick.edge + placeTick.edge;
                if (simTick % 250u == 0u &&
                    g_edgeHeld + g_edgeLegs != g_edgePrinted) {
                    g_edgePrinted = g_edgeHeld + g_edgeLegs;
                    std::fprintf(stderr,
                                 "[kray] tick=%llu этаж=%d | остановлено у края "
                                 "%llu тело-тиков, ног брошено у края %llu\n",
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor,
                                 static_cast<unsigned long long>(g_edgeHeld),
                                 static_cast<unsigned long long>(g_edgeLegs));
                }
                for (std::size_t r = 0; r < game::kSteerRankCount; ++r) {
                    g_pelengClaims[r] += guideTick.byRank[r];
                    g_pelengDir[r] += guideTick.pelengByRank[r];
                    g_pelengStalled[r] += guideTick.stalledByRank[r];
                }
                if (simTick % 1250u == 0u) {
                    const game::SteerCensus cen =
                        game::steer_census(reg, activeLayer, simTick);
                    char row[768];
                    int at = 0;
                    for (std::size_t r = 1; r < game::kSteerRankCount; ++r) {
                        if (cen.led[r] == 0 && g_pelengClaims[r] == 0) continue;
                        at += std::snprintf(
                            row + at, sizeof(row) - static_cast<std::size_t>(at),
                            " | %s %u/%u (пеленг %u/%u) заявок %llu/%llu (пеленг %llu)",
                            game::kSteerRankRows[r].name, cen.stalled[r],
                            cen.led[r], cen.stalledPeleng[r], cen.peleng[r],
                            static_cast<unsigned long long>(g_pelengStalled[r]),
                            static_cast<unsigned long long>(g_pelengClaims[r]),
                            static_cast<unsigned long long>(g_pelengDir[r]));
                        if (at >= static_cast<int>(sizeof(row)) - 1) break;
                    }
                    for (std::size_t r = 0; r < game::kSteerRankCount; ++r)
                        g_pelengClaims[r] = g_pelengDir[r] = g_pelengStalled[r] = 0;
                    std::fprintf(stderr, "[peleng] tick=%llu этаж=%d стоит/ведёт%s\n",
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor, at > 0 ? row : " нет");
                    const game::SheetCensus sc =
                        game::sheet_census(reg, pool, activeLayer);
                    std::fprintf(stderr,
                                 "[rpg] tick=%llu этаж=%d листов %u | нажили "
                                 "опыт %u, уровней +%u, высший ур. %u\n",
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor, sc.bodies, sc.grown, sc.levels,
                                 static_cast<unsigned>(sc.top));
                    const game::PaceCensus pc = game::pace_census(reg, activeLayer);
                    std::fprintf(stderr,
                                 "[темп] tick=%llu этаж=%d тел %u | медленнее "
                                 "нормы %u (мин. %.2f), быстрее %u, средний %.3f | "
                                 "доля бега (вода) средняя %.2f, ниже половины у %u, "
                                 "визитов бега за окно %llu\n",
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor, pc.bodies, pc.slower,
                                 static_cast<double>(pc.slowest), pc.faster,
                                 static_cast<double>(pc.mean),
                                 static_cast<double>(pc.runMean), pc.halfRun,
                                 static_cast<unsigned long long>(runPaidVisits));
                    runPaidVisits = 0;
                    {
                        std::uint32_t bodies = 0, withPerks = 0, taken = 0, owed = 0,
                                      attrOwed = 0, gated = 0, gatedHolds = 0;
                        double speedSum = 0.0;
                        for (auto pe : reg.view<game::NpcRef, game::RpgStats, Transform>()) {
                            if (reg.get<Transform>(pe).layer != activeLayer) continue;
                            if (reg.any_of<game::Dead, game::Corpse>(pe)) continue;
                            const game::RpgStats& rs = reg.get<game::RpgStats>(pe);
                            ++bodies;
                            const std::uint32_t n = game::perks_taken(rs);
                            if (n != 0) ++withPerks;
                            taken += n;
                            owed += game::perk_points(rs);
                            attrOwed += rs.attrPoints;
                            for (game::PerkId p = 0; p < game::kPerkCount; ++p) {
                                const game::CondId need = game::kPerkTable[p].need;
                                if (!game::has_perk(rs, p) || need == game::kNoCond) continue;
                                ++gated;
                                gatedHolds +=
                                    game::cond_eval({.view = &condView, .self = pe}, need) ? 1u : 0u;
                            }
                            speedSum += game::body_quantity(reg, pe, game::Quantity::Speed,
                                                            simTick);
                        }
                        std::fprintf(stderr,
                                     "[перки] tick=%llu этаж=%d тел %u, с перками %u, "
                                     "взято %u, очков не потрачено %u (атрибутов %u), "
                                     "перков с условием %u, условие истинно у %u | "
                                     "средний множитель скорости %.3f\n",
                                     static_cast<unsigned long long>(simTick), currentFloor,
                                     bodies, withPerks, taken, owed, attrOwed, gated,
                                     gatedHolds, bodies ? speedSum / bodies : 1.0);
                    }
                    {
                        std::uint32_t bodies = 0;
                        double attrSum[game::kAttrCount] = {};
                        double hpSum = 0.0, psiSum = 0.0, carrySum = 0.0, forceSum = 0.0;
                        for (auto pe : reg.view<game::NpcRef, game::RpgStats, Transform>()) {
                            if (reg.get<Transform>(pe).layer != activeLayer) continue;
                            if (reg.any_of<game::Dead, game::Corpse>(pe)) continue;
                            const game::RpgStats& rs = reg.get<game::RpgStats>(pe);
                            ++bodies;
                            for (std::size_t a = 0; a < game::kAttrCount; ++a)
                                attrSum[a] += rs.attr[a];
                            hpSum += game::body_max_hp(reg, pe, simTick);
                            psiSum += game::body_max_psi(reg, pe, simTick);
                            carrySum += game::carry_capacity_g(game::body_quantity(
                                            reg, pe, game::Quantity::Carry, simTick)) /
                                        1000.0;
                            forceSum += game::body_quantity(reg, pe, game::Quantity::Force,
                                                            simTick);
                        }
                        const double n = bodies ? static_cast<double>(bodies) : 1.0;
                        char attrRow[160];
                        int attrAt = 0;
                        for (std::size_t a = 0; a < game::kAttrCount && attrAt >= 0 &&
                                                attrAt < static_cast<int>(sizeof(attrRow));
                             ++a)
                            attrAt += std::snprintf(attrRow + attrAt,
                                                    sizeof(attrRow) - static_cast<std::size_t>(attrAt),
                                                    " %s %.2f", game::kAttrTag[a], attrSum[a] / n);
                        std::fprintf(stderr,
                                     "[лист] tick=%llu этаж=%d тел %u |%s | HP %.1f пси %.1f "
                                     "ноша %.1f кг сила тела %.3f\n",
                                     static_cast<unsigned long long>(simTick), currentFloor,
                                     bodies, attrRow, hpSum / n, psiSum / n, carrySum / n,
                                     forceSum / n);
                        game::sheet_laws_print(attrSum, n, simTick, currentFloor);
                    }
                    // ВЕЩИ (items-as-props П0): лежащие телом и записи в руке —
                    // цена «лежащее = твердотело» (П1) и «вещь в гнезде» (П2).
                    const game::ThingCensus tc =
                        game::thing_census(reg, pool, activeLayer);
                    std::fprintf(stderr,
                                 "[вещь] tick=%llu этаж=%d лежит тел %u (предметов "
                                 "%u) | тел %u, с вещью в руке %u (рук %u) | "
                                 "пропов в руках %u\n",
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor, tc.lying, tc.lyingItems, tc.bodies,
                                 tc.armed, tc.hands, tc.carried);
                    // РАНГ — перепись всего пула (verbs-xp О5): опыт + стоимость.
                    const game::NpcRef* pref =
                        reg.valid(player) ? reg.try_get<const game::NpcRef>(player)
                                          : nullptr;
                    const game::RankCensus rc = game::rank_census(
                        reg, pool, pref != nullptr ? pref->id : game::kInvalidNpc);
                    char rankRow[640];
                    int rat = 0;
                    for (std::size_t i = 0; i < game::kRankTop; ++i) {
                        const game::RankEntry& r = rc.top[i];
                        if (r.id == game::kInvalidNpc) break;
                        rat += std::snprintf(
                            rankRow + rat, sizeof(rankRow) - static_cast<std::size_t>(rat),
                            " %zu.#%u %s ур.%u опыт %llu ₽%lld", i + 1,
                            static_cast<unsigned>(r.id),
                            game::faction_name(static_cast<game::Faction>(
                                pool.faction(r.id))),
                            static_cast<unsigned>(r.level),
                            static_cast<unsigned long long>(r.xp),
                            static_cast<long long>(r.value));
                        if (rat >= static_cast<int>(sizeof(rankRow)) - 1) break;
                    }
                    std::fprintf(stderr,
                                 "[rank] tick=%llu записей %u |%s | игрок %u-й "
                                 "(ур.%u опыт %llu ₽%lld)\n",
                                 static_cast<unsigned long long>(simTick),
                                 rc.records, rat > 0 ? rankRow : " нет", rc.place,
                                 static_cast<unsigned>(rc.who.level),
                                 static_cast<unsigned long long>(rc.who.xp),
                                 static_cast<long long>(rc.who.value));
                }
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Guide, steerProbe);
                lookTick = game::look_step(reg, activeLayer,
                                           steer_frame_of(&activeWorld.gravity()),
                                           simTick);
                game::carry_frame_step(reg, stack);

                const auto profDoorsT0 = prof_now();
                const std::uint32_t openedDoors = game::door_crowd_step(
                    stack.layer(activeLayer), doors, reg, activeLayer,
                    simTick, doorDirty, &noiseField);
                prof_add(kProfDoors, profDoorsT0);
                if (openedDoors) {
                    std::fprintf(stderr,
                                 "[door] толпа открыла %u | tick=%llu floor=%d\n",
                                 static_cast<unsigned>(openedDoors),
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor);
                }

                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Noise, steerProbe);

                if (steerProbeOn) {
                    game::steer_probe_end(reg, steerProbe);
                    if (steerProbe.ticks - steerProbeLastPrint >= 250) {
                        steerProbeLastPrint = steerProbe.ticks;
                        const double t = static_cast<double>(steerProbe.ticks);
                        char links[512];
                        int at = 0;
                        for (std::size_t i = 0; i < game::kSteerLinkCount; ++i) {
                            at += std::snprintf(
                                links + at, sizeof(links) - static_cast<std::size_t>(at),
                                " %s=%.1f", game::kSteerLinkRows[i].name,
                                static_cast<double>(steerProbe.wrote[i]) / t);
                            if (at >= static_cast<int>(sizeof(links)) - 1) break;
                        }
                        std::fprintf(stderr,
                                     "[vedenie] floor=%d окно=%llu тиков тел/тик=%.1f "
                                     "(из них с тождеством=%.1f) записей/тик:%s\n",
                                     currentFloor,
                                     static_cast<unsigned long long>(steerProbe.ticks),
                                     static_cast<double>(steerProbe.bodies) / t,
                                     static_cast<double>(steerProbe.agents) / t, links);
                        char stolen[512];
                        at = 0;
                        for (std::size_t i = 0; i < game::kSteerLinkCount; ++i) {
                            if (steerProbe.stole[i] == 0) continue;
                            at += std::snprintf(
                                stolen + at, sizeof(stolen) - static_cast<std::size_t>(at),
                                " %s=%llu", game::kSteerLinkRows[i].name,
                                static_cast<unsigned long long>(steerProbe.stole[i]));
                            if (at >= static_cast<int>(sizeof(stolen)) - 1) break;
                        }
                        if (at == 0) std::snprintf(stolen, sizeof(stolen), " нет");
                        std::fprintf(
                            stderr,
                            "[vedenie] ДВОЙНЫХ ЗАПИСЕЙ тел=%llu (%.2f/тик, %.3f%% тел) "
                            "| перебил чужую запись:%s | рулевой написал проп=%llu\n",
                            static_cast<unsigned long long>(steerProbe.twice),
                            static_cast<double>(steerProbe.twice) / t,
                            steerProbe.agents != 0
                                ? 100.0 * static_cast<double>(steerProbe.twice) /
                                      static_cast<double>(steerProbe.agents)
                                : 0.0,
                            stolen,
                            static_cast<unsigned long long>(steerProbe.otherWritten));
                        std::fprintf(
                            stderr,
                            "[vedenie] БЕЗ ПИСАТЕЛЯ тел=%llu (%.1f%% тождеств) по "
                            "решателю: человек=%llu житель=%llu монстр=%llu труп=%llu\n",
                            static_cast<unsigned long long>(steerProbe.never),
                            steerProbe.agents != 0
                                ? 100.0 * static_cast<double>(steerProbe.never) /
                                      static_cast<double>(steerProbe.agents)
                                : 0.0,
                            static_cast<unsigned long long>(steerProbe.neverByDec[0]),
                            static_cast<unsigned long long>(steerProbe.neverByDec[1]),
                            static_cast<unsigned long long>(steerProbe.neverByDec[2]),
                            static_cast<unsigned long long>(steerProbe.neverByDec[3]));
                        char hist[256];
                        at = 0;
                        for (std::size_t i = 0; i <= game::kSteerLinkCount; ++i) {
                            if (steerProbe.writersHist[i] == 0) continue;
                            at += std::snprintf(
                                hist + at, sizeof(hist) - static_cast<std::size_t>(at),
                                " %zu=%llu", i,
                                static_cast<unsigned long long>(
                                    steerProbe.writersHist[i]));
                            if (at >= static_cast<int>(sizeof(hist)) - 1) break;
                        }
                        std::fprintf(stderr, "[vedenie] писателей на тело:%s\n", hist);
                    }
                }
                const auto profPhysT0 = prof_now();
                static std::vector<std::uint32_t> pinCells;
                pinCells.clear();
                const game::PinTally pins =
                    game::prop_pins_sync(reg, stack, activeLayer, &pinCells);
                if (!pinCells.empty())
                    (void)geometry_changed(game::GeomWriter::Pin, activeLayer, pinCells,
                                           0x9123A000u);
                if (pins.added != 0 || pins.removed != 0)
                    std::fprintf(stderr,
                                 "[твердь] t=%llu пропы на якоре: +%u −%u, "
                                 "закреплено %u, атомов %llu\n",
                                 static_cast<unsigned long long>(simTick),
                                 pins.added, pins.removed, pins.props,
                                 static_cast<unsigned long long>(pins.atoms));
                if (const std::uint32_t bad = physics_step(reg, stack, kSimDt))
                    std::fprintf(stderr,
                                 "[физика] t=%llu тел с не конечной позицией или "
                                 "скоростью: %u — обнулены\n",
                                 static_cast<unsigned long long>(simTick), bad);
                prof_add(kProfPhysics, profPhysT0);
                game::gait_step(reg, stack, activeLayer, kSimDt);
                if (reg.valid(player)) {
                    const Controller* sc = reg.try_get<const Controller>(player);
                    const Velocity* sv = reg.try_get<const Velocity>(player);
                    if (sc != nullptr && sv != nullptr && !sc->fly &&
                        (sc->wishDir.x != 0.0f || sc->wishDir.y != 0.0f)) {
                        const vec3 g = activeWorld.gravity().at(
                            reg.get<Transform>(player).pos);
                        const float gl2 = dot(g, g);
                        const vec3 vt =
                            gl2 > 0.0f ? sv->v - g * (dot(sv->v, g) / gl2) : sv->v;
                        const float v = length(vt);
                        ++shag.wish;
                        shag.vSum += static_cast<double>(v);
                        shag.wantSum += static_cast<double>(sc->moveSpeed);
                        if (v < shag.vMin) shag.vMin = v;
                        if (const Climb* scl = reg.try_get<const Climb>(player)) {
                            shag.rising += scl->rising ? 1u : 0u;
                            shag.hit += scl->hit ? 1u : 0u;
                        }
                    }
                }
                if (simTick % static_cast<std::uint64_t>(kSimHz) == 0u && shag.wish > 0u) {
                    const game::NpcRef* snr = reg.try_get<game::NpcRef>(player);
                    const Climb* scl = reg.try_get<const Climb>(player);
                    const Controller* sc = reg.try_get<const Controller>(player);
                    float sleep = -1.0f, water = -1.0f, food = -1.0f;
                    float needsX = 1.0f, loadX = 1.0f, carriedKg = 0.0f, capKg = 0.0f;
                    if (snr != nullptr && pool.valid(snr->id)) {
                        const game::Needs& nd = pool.needs(snr->id);
                        if (nd.seeded != 0) needsX = game::needs_speed_scale(nd);
                        sleep = nd.sleep;
                        water = nd.water;
                        food = nd.food;
                        const std::uint32_t carriedG =
                            game::inventory_mass_g(pool.inventory(snr->id));
                        const std::uint32_t capG = game::carry_capacity_g(
                            game::body_quantity(reg, player, game::Quantity::Carry, simTick));
                        loadX = game::encumbrance_of(carriedG, capG).speedScale;
                        carriedKg = static_cast<float>(carriedG) * 0.001f;
                        capKg = static_cast<float>(capG) * 0.001f;
                    }
                    const float pace = scl != nullptr ? scl->pace : 1.0f;
                    const float rest = needsX * loadX > 0.0f ? pace / (needsX * loadX) : 0.0f;
                    const double n = static_cast<double>(shag.wish);
                    std::fprintf(
                        stderr,
                        "[shag] t=%llu хотел %u/%d тиков %s | v факт %.2f (мин %.2f) / "
                        "замысел %.2f м/с | подъём %u, удар %u тиков | темп %.2f = "
                        "нужды×%.2f · ноша×%.2f · рост×%.2f | лист·эфф×%.2f, доля "
                        "бега %.2f | сон %.0f вода %.0f еда %.0f | груз %.1f/%.1f кг\n",
                        static_cast<unsigned long long>(simTick), shag.wish, kSimHz,
                        sc != nullptr && sc->run ? "бег" : "шаг", shag.vSum / n,
                        static_cast<double>(shag.vMin), shag.wantSum / n, shag.rising,
                        shag.hit, static_cast<double>(pace), static_cast<double>(needsX),
                        static_cast<double>(loadX), static_cast<double>(rest),
                        static_cast<double>(game::body_quantity(
                            reg, player, game::Quantity::Speed, simTick)),
                        static_cast<double>(scl != nullptr ? scl->run : 1.0f),
                        static_cast<double>(sleep), static_cast<double>(water),
                        static_cast<double>(food), static_cast<double>(carriedKg),
                        static_cast<double>(capKg));
                    shag = {};
                }
                const auto profRigidT0 = prof_now();
                rigid_body_step(reg, stack, kSimDt);
                prof_add(kProfRigid, profRigidT0);
                const auto profImpactT0 = prof_now();
                game::attachment_reaper_step(reg);
                game::impact_damage_step(reg, pool, &particleBursts, nullptr, &noiseField);
                // Контакт с опасной материей (кислота, огонь, газ из
                // materials.csv) — один закон на все тела без спец-кода.
                game::material_damage_step(reg, pool, stack, activeLayer,
                                           kSimDt, &particleBursts);
                prof_add(kProfImpact, profImpactT0);
                if (doorWanted) {
                    doorWanted = false;
                    // E исполняет РОВНО ПОКАЗАННОЕ: дверь работает, только
                    // если она и есть цель под прицелом ([game/focus.h]).
                    if (reg.valid(player) &&
                        g_focus.what == game::Focus::What::Portal &&
                        g_focus.portal < doors.list.size()) {
                        const MaskGroup& fp = doors.list[g_focus.portal];
                        const bool toggled = game::door_toggle_at(
                            stack.layer(activeLayer), doors, g_focus.portal,
                            reg, activeLayer, doorDirty, nav.network(), simTick);
                        if (toggled) {
                            game::noise_publish(
                                noiseField, activeLayer, fp.centre,
                                game::sound_noise(game::SoundRow::Door),
                                game::noise_actor_token(
                                    static_cast<std::uint32_t>(
                                        entt::to_integral(player))));
                        } else if (game::door_in_hermetic_zone(stack.layer(activeLayer), fp) &&
                                   game::door_closed(stack.layer(activeLayer), fp)) {
                            std::snprintf(deedNote, sizeof deedNote,
                                          "Гермодверь обесточена — проверьте щиток");
                            deedNoteAt = simTick;
                        }
                    }
                }

                static const char* kPourEnv = std::getenv("GIGA_POUR");
                if (kPourEnv) {
                    if (simTick == 200 && reg.valid(player)) {
                        const float pr =
                            static_cast<float>(std::atof(kPourEnv));
                        consoleCtx.paintRadius = pr > 0.0f ? pr : 1.0f;
                        consoleCtx.paintMat = material_row("water");
                        static const char* kPourMatEnv =
                            std::getenv("GIGA_POUR_MAT");
                        if (kPourMatEnv) {
                            const CellType pm = material_id_by_name(kPourMatEnv);
                            if (pm < kMatCount)
                                consoleCtx.paintMat = pm;
                            else
                                std::fprintf(stderr,
                                             "[pour-probe] unknown material "
                                             "'%s', water used\n",
                                             kPourMatEnv);
                        }
                        std::fprintf(stderr, "[pour-probe] pouring at tick 200\n");
                    }
                    if ((simTick == 600 || simTick == 1200 ||
                         simTick == 1800) && reg.valid(player)) {
                        const CellType pourMat = consoleCtx.paintMat;
                        constexpr float kSubSize = kCellSize / 8.0f;
                        constexpr int kSubSpan = kMacroDim * 8;
                        const vec3 pp = reg.get<Transform>(player).pos;
                        const int psx = static_cast<int>(
                            std::floor(pp.x / kSubSize));
                        const int psy = static_cast<int>(
                            std::floor(pp.y / kSubSize));
                        const int pcx = wrap_macro(static_cast<int>(
                            std::floor(pp.x / kCellSize)));
                        const int pcy = wrap_macro(static_cast<int>(
                            std::floor(pp.y / kCellSize)));
                        const int pcz = wrap_macro(static_cast<int>(
                            std::floor(pp.z / kCellSize)));
                        World& pw = stack.layer(activeLayer);
                        const SubField<CellType>* pf =
                            pw.subfields().find<CellType>(kSubMaterialName);
                        auto sdiff = [](int a, int b) {
                            int d = (a - b) % kSubSpan;
                            if (d > kSubSpan / 2) d -= kSubSpan;
                            if (d < -kSubSpan / 2) d += kSubSpan;
                            return d;
                        };
                        long qXp = 0, qXn = 0, qYp = 0, qYn = 0;
                        int rXp = 0, rXn = 0, rYp = 0, rYn = 0;
                        for (int dz = -3; dz <= 3; ++dz)
                            for (int dy = -8; dy <= 8; ++dy)
                                for (int dx = -8; dx <= 8; ++dx) {
                                    const int cx = wrap_macro(pcx + dx);
                                    const int cy = wrap_macro(pcy + dy);
                                    const std::size_t ci = macro_index(
                                        cx, cy, wrap_macro(pcz + dz));
                                    const CellType* pg =
                                        pf ? pf->page(ci) : nullptr;
                                    if (!pg) continue;
                                    for (int b = 0; b < kSubVoxels; ++b) {
                                        if (pg[b] != pourMat) continue;
                                        const int sx = sdiff(
                                            cx * 8 + (b & 7), psx);
                                        const int sy = sdiff(
                                            cy * 8 + ((b >> 3) & 7), psy);
                                        if (sx > 0) { qXp++; rXp = std::max(rXp, sx); }
                                        if (sx < 0) { qXn++; rXn = std::max(rXn, -sx); }
                                        if (sy > 0) { qYp++; rYp = std::max(rYp, sy); }
                                        if (sy < 0) { qYn++; rYn = std::max(rYn, -sy); }
                                    }
                                }
                        std::fprintf(
                            stderr,
                            "[pour-probe] tick %llu: quanta +x %ld -x %ld "
                            "+y %ld -y %ld | reach +x %d -x %d +y %d -y %d\n",
                            static_cast<unsigned long long>(simTick), qXp, qXn,
                            qYp, qYn, rXp, rXn, rYp, rYn);
                        int zHist[9] = {};
                        for (int dz = -5; dz <= 3; ++dz)
                            for (int dy = -8; dy <= 8; ++dy)
                                for (int dx = -8; dx <= 8; ++dx) {
                                    const std::size_t ci = macro_index(
                                        wrap_macro(pcx + dx),
                                        wrap_macro(pcy + dy),
                                        wrap_macro(pcz + dz));
                                    const CellType* pg =
                                        pf ? pf->page(ci) : nullptr;
                                    if (!pg) continue;
                                    for (int b = 0; b < kSubVoxels; ++b)
                                        if (pg[b] == pourMat)
                                            ++zHist[dz + 5];
                                }
                        int poolDz = 0;
                        for (int z = 0; z < 9; ++z)
                            if (zHist[z] > zHist[poolDz + 5]) poolDz = z - 5;
                        const int poolCz = wrap_macro(pcz + poolDz);
                        std::fprintf(stderr, "[pour-map] pool plane dz %+d (%d quanta)\n",
                                     poolDz, zHist[poolDz + 5]);
                        int wq[17][17] = {};
                        for (int dy = -8; dy <= 8; ++dy)
                            for (int dx = -8; dx <= 8; ++dx) {
                                const std::size_t ci = macro_index(
                                    wrap_macro(pcx + dx),
                                    wrap_macro(pcy + dy), poolCz);
                                const CellType* pg =
                                    pf ? pf->page(ci) : nullptr;
                                if (!pg) continue;
                                for (int b = 0; b < kSubVoxels; ++b)
                                    if (pg[b] == pourMat)
                                        ++wq[dy + 8][dx + 8];
                            }
                        for (int dy = 8; dy >= -8; --dy) {
                            char row[18];
                            for (int dx = -8; dx <= 8; ++dx) {
                                const int q = wq[dy + 8][dx + 8];
                                row[dx + 8] = q == 0 ? '.'
                                              : q < 10 ? char('0' + q)
                                              : q < 100 ? 'x' : 'X';
                            }
                            row[17] = 0;
                            std::fprintf(stderr, "[pour-map] %s\n", row);
                        }
                        int printed = 0;
                        for (int dy = -8; dy <= 8 && printed < 10; ++dy)
                            for (int dx = -8; dx <= 8 && printed < 10; ++dx) {
                                if (wq[dy + 8][dx + 8] != 0) continue;
                                bool frontier = false;
                                for (int k = 0; k < 4; ++k) {
                                    const int nx = dx + (k == 0) - (k == 1);
                                    const int ny = dy + (k == 2) - (k == 3);
                                    if (nx < -8 || nx > 8 || ny < -8 ||
                                        ny > 8)
                                        continue;
                                    if (wq[ny + 8][nx + 8] >= 8)
                                        frontier = true;
                                }
                                if (!frontier) continue;
                                const int cx = wrap_macro(pcx + dx);
                                const int cy = wrap_macro(pcy + dy);
                                const std::size_t ci =
                                    macro_index(cx, cy, poolCz);
                                const CellType base =
                                    pw.grid().cell(cx, cy, poolCz);
                                const SubMask& mk = pw.grid().masks()[ci];
                                int mbits = 0;
                                for (int wI = 0; wI < int(kSubMaskWords); ++wI)
                                    mbits += std::popcount(mk.words[wI]);
                                const CellType* pg =
                                    pf ? pf->page(ci) : nullptr;
                                int hist[4] = {};
                                CellType top[4] = {};
                                int nAtoms = 0;
                                if (pg)
                                    for (int b = 0; b < kSubVoxels; ++b) {
                                        if (pg[b] == kCellAir) continue;
                                        ++nAtoms;
                                        for (int h = 0; h < 4; ++h) {
                                            if (top[h] == pg[b]) {
                                                ++hist[h];
                                                break;
                                            }
                                            if (hist[h] == 0) {
                                                top[h] = pg[b];
                                                hist[h] = 1;
                                                break;
                                            }
                                        }
                                    }
                                int fw = 0, fs = 0;
                                {
                                    int bdx = 0, bdy = 0;
                                    for (int k = 0; k < 4; ++k) {
                                        const int nx = dx + (k == 0) - (k == 1);
                                        const int ny = dy + (k == 2) - (k == 3);
                                        if (nx < -8 || nx > 8 || ny < -8 ||
                                            ny > 8)
                                            continue;
                                        if (wq[ny + 8][nx + 8] >= 8) {
                                            bdx = nx; bdy = ny; break;
                                        }
                                    }
                                    const int wcx = wrap_macro(pcx + bdx);
                                    const int wcy = wrap_macro(pcy + bdy);
                                    const std::size_t wci =
                                        macro_index(wcx, wcy, poolCz);
                                    const CellType* wpg =
                                        pf ? pf->page(wci) : nullptr;
                                    const SubMask& wm =
                                        pw.grid().masks()[wci];
                                    const int ax = bdx != dx ? 0 : 1;
                                    const int plane =
                                        (ax == 0 ? bdx < dx : bdy < dy)
                                            ? 7 : 0;
                                    for (int u = 0; u < 8; ++u)
                                        for (int v = 0; v < 8; ++v) {
                                            const int b2 =
                                                ax == 0
                                                    ? sub_bit(plane, u, v)
                                                    : sub_bit(u, plane, v);
                                            if (wpg &&
                                                wpg[b2] == material_row("water"))
                                                ++fw;
                                            if (wm.test(b2)) ++fs;
                                        }
                                }
                                std::fprintf(
                                    stderr,
                                    "[pour-dry] d(%+d,%+d) base %s mask %d "
                                    "page %s atoms %d top %s:%d %s:%d | "
                                    "liq %.2f gas %.2f | seam seen %d lazy "
                                    "%d | wet-face water %d solid %d\n",
                                    dx, dy,
                                    kMatNames[static_cast<int>(base)], mbits,
                                    pg ? "yes" : "NO", nAtoms,
                                    hist[0] ? kMatNames[static_cast<int>(
                                                  top[0])]
                                            : "-",
                                    hist[0],
                                    hist[1] ? kMatNames[static_cast<int>(
                                                  top[1])]
                                            : "-",
                                    hist[1], liquid_frac_at(pw, ci),
                                    gas_frac_at(pw, ci),
                                    int(mediumPass.seam_seen(
                                        static_cast<std::uint32_t>(ci))),
                                    int(mediumPass.seam_lazy(
                                        static_cast<std::uint32_t>(ci))),
                                    fw, fs);
                                ++printed;
                            }
                    }
                }
                if (consoleCtx.paintRadius > 0.0f && reg.valid(player)) {
                    const float r = consoleCtx.paintRadius;
                    const CellType paintMat = consoleCtx.paintMat;
                    consoleCtx.paintRadius = 0.0f;
                    const vec3 ppos = reg.get<Transform>(player).pos;
                    const auto& camTag = reg.get<Controller>(player);
                    const vec3 fwd = camera_forward(
                        camTag.yaw, camTag.pitch,
                        steer_frame_of(&stack.layer(reg.get<Transform>(player).layer)
                                            .gravity()));
                    const float reach = 1.0f + r;
                    const vec3 c{ppos.x + fwd.x * reach, ppos.y + fwd.y * reach,
                                 ppos.z + fwd.z * reach};
                    World& w = stack.layer(activeLayer);
                    const float sv = kCellSize / kSubDim;
                    std::vector<std::uint32_t> painted;
                    const int bx = static_cast<int>(std::floor(c.x / sv));
                    const int by = static_cast<int>(std::floor(c.y / sv));
                    const int bz = static_cast<int>(std::floor(c.z / sv));
                    (void)write_matter_sphere(w, c, r, paintMat,
                                              kMatterBudgetUnlimited,
                                              MatterWriteMode::Replace, painted);
                    if (material_phase(paintMat) == MatPhase::Solid &&
                        !painted.empty()) {
                        const int dcx = wrap_macro(static_cast<int>(
                            std::floor(static_cast<float>(bx) / kSubDim)));
                        const int dcy = wrap_macro(static_cast<int>(
                            std::floor(static_cast<float>(by) / kSubDim)));
                        const int dcz = wrap_macro(static_cast<int>(
                            std::floor(static_cast<float>(bz) / kSubDim)));
                        static CarveResult paintDetach;
                        if (detach_scan(w, dcx, dcy, dcz,
                                        ((bx % kSubDim) + kSubDim) % kSubDim,
                                        ((by % kSubDim) + kSubDim) % kSubDim,
                                        ((bz % kSubDim) + kSubDim) % kSubDim,
                                        carveScratch, paintDetach) > 0)
                            painted.insert(painted.end(),
                                           paintDetach.dirtyCells.begin(),
                                           paintDetach.dirtyCells.end());
                    }
                    std::sort(painted.begin(), painted.end());
                    painted.erase(std::unique(painted.begin(), painted.end()),
                                  painted.end());
                    if (!painted.empty()) {
                        // Кисть пишет и твёрдое, и текучее — строка `Brush`
                        // платит полный долг, как карв.
                        geometry_changed(game::GeomWriter::Brush, activeLayer,
                                         painted, 0xB7054000u);
                        light_log("[paint] mat %u: %zu cells at "
                                  "(%.1f %.1f %.1f), table now %zu lamps\n",
                                  static_cast<unsigned>(paintMat),
                                  painted.size(), static_cast<double>(c.x),
                                  static_cast<double>(c.y),
                                  static_cast<double>(c.z),
                                  g_lampTable.lamps.size());
                    }
                }
                {
                    static bool once = false;
                    if (!once) {
                        once = true;
                        const char* e = std::getenv("GIGA_REGROW_WATCH");
                        g_regrowWatch = e ? std::atoi(e) : 0;
                        if (g_regrowWatch < 0) g_regrowWatch = 0;
                    }
                }
                auto carve_settle = [&](std::uint32_t seed) {
                    g_carveT.carved = true;
                    g_carveT.cells += carveResult.dirtyCells.size();
                    // Пыль и обломки, тонированные срезанным материалом, —
                    // СВОЁ у карва, а не долг перед производными мира.
                    const auto ct0 = std::chrono::steady_clock::now();
                    spawn_carve_particles(verletPass, carveResult, seed);
                    g_carveT.partMs += carve_ms_since(ct0);
                    geometry_changed(game::GeomWriter::Carve, activeLayer,
                                     carveResult.dirtyCells, seed, &g_carveT);
                    if (g_regrowWatch > 0) {
                        constexpr std::size_t kRegrowCap = 8192;
                        if (g_regrowRing.size() < kRegrowCap)
                            g_regrowRing.resize(kRegrowCap, RegrowAtom{0, 0});
                        for (const CarvedVoxel& v : carveResult.destroyed) {
                            g_regrowRing[g_regrowHead] = RegrowAtom{
                                (v.cell << 9) | v.bit, v.mat};
                            g_regrowHead = (g_regrowHead + 1) % kRegrowCap;
                        }
                    }
                };
                if (g_regrowWatch >= 1 &&
                    (g_regrowWatch >= 2 || (simTick % 25u) == 0u) &&
                    activeLayer != kInvalidLayer)
                    regrow_check(stack.layer(activeLayer), voxelMirror,
                                 "сим", simTick);
                static const char* kCarveProbeEnv =
                    std::getenv("GIGA_CARVE_PROBE");
                if (kCarveProbeEnv && activeLayer != kInvalidLayer) {
                    static vec3 probeP{};
                    static bool probeInit = false;
                    static std::vector<std::pair<std::uint32_t, CellType>>
                        holeAtoms;
                    if (!probeInit && simTick >= 250) {
                        probeInit = true;
                        float px = 0, py = 0, pz = 0;
                        if (std::sscanf(kCarveProbeEnv, "%f,%f,%f", &px, &py,
                                        &pz) == 3)
                            probeP = vec3{px, py, pz};
                        else if (reg.valid(player)) {
                            const vec3 pp = reg.get<Transform>(player).pos;
                            probeP = vec3{pp.x, pp.y, pp.z - 1.0f};
                        }
                    }
                    static const float kOff[8][2] = {
                        {0.0f, 0.0f},  {0.9f, 0.8f},  {0.8f, 0.5f},
                        {1.4f, 0.9f},  {2.2f, 0.8f},  {1.0f, 0.0f},
                        {0.3f, 0.4f},  {1.8f, 0.4f}};
                    const bool hitNow = probeInit && simTick >= 300 &&
                                        simTick < 300 + 8 * 60 &&
                                        ((simTick - 300) % 60u) == 0u;
                    if (hitNow) {
                        const auto hi = (simTick - 300) / 60u;
                        CarveOp op;
                        op.x = probeP.x + kOff[hi][0];
                        op.y = probeP.y + kOff[hi][1];
                        op.z = probeP.z;
                        op.radius = 0.55f;
                        op.power = 64;
                        op.seed = static_cast<std::uint32_t>(simTick);
                        const std::int32_t rem = carve_sphere(
                            stack.layer(activeLayer), op, carveScratch,
                            carveResult);
                        if (rem > 0) carve_settle(op.seed);
                        for (const CarvedVoxel& v : carveResult.destroyed)
                            holeAtoms.emplace_back((v.cell << 9) | v.bit,
                                                   v.mat);
                        std::fprintf(stderr,
                                     "[carve-probe] hit %llu at "
                                     "(%.1f,%.1f,%.1f) removed %d (det %zu, "
                                     "tracked %zu)\n",
                                     static_cast<unsigned long long>(hi),
                                     op.x, op.y, op.z, rem,
                                     carveResult.detached.size(),
                                     holeAtoms.size());
                    }
                    // Проверка ПОСЛЕ каждого удара (через 30 тиков) и в конце.
                    const bool checkNow = probeInit &&
                        ((simTick >= 330 && simTick < 850 &&
                          ((simTick - 330) % 60u) == 0u) ||
                         simTick == 1000);
                    if (checkNow && !holeAtoms.empty()) {
                        World& pw = stack.layer(activeLayer);
                        const SubField<CellType>* pf =
                            pw.subfields().find<CellType>(kSubMaterialName);
                        int solidAgain = 0, mobileNow = 0;
                        CellType firstMat = 0;
                        for (auto& [k, was] : holeAtoms) {
                            const std::size_t ci = k >> 9;
                            const int bit = static_cast<int>(k & 511u);
                            const CellType* pg = pf ? pf->page(ci) : nullptr;
                            CellType m = kCellAir;
                            if (pg) m = pg[bit];
                            else {
                                const CellType base = pw.grid().types()[ci];
                                const SubMask& mk = pw.grid().masks()[ci];
                                if (mk.test(bit)) m = base;
                                else if (mk.empty() &&
                                         material_is_medium(base))
                                    m = base;
                            }
                            if (m == kCellAir) continue;
                            if (material_is_medium(m)) ++mobileNow;
                            else {
                                ++solidAgain;
                                if (!firstMat) firstMat = m;
                            }
                        }
                        std::fprintf(stderr,
                                     "[carve-probe] tick %llu: %zu atoms -> "
                                     "mobile %d, SOLID AGAIN %d%s%s\n",
                                     static_cast<unsigned long long>(simTick),
                                     holeAtoms.size(), mobileNow, solidAgain,
                                     solidAgain ? " мат " : "",
                                     solidAgain
                                         ? kMatNames[static_cast<int>(
                                               firstMat)]
                                         : "");
                        if (simTick == 1000) {
                            sync_seam(activeLayer, true);
                            const bool ok = voxelMirror.verify(
                                stack.layer(activeLayer));
                            std::fprintf(stderr,
                                         "[carve-probe] mirror verify: %s\n",
                                         ok ? "OK" : "DIVERGED");
                        }
                    }
                }
                if (consoleCtx.carveRadius > 0.0f && reg.valid(player)) {
                    const vec3 ppos = reg.get<Transform>(player).pos;
                    const auto& camTag = reg.get<Controller>(player);
                    const vec3 fwd = camera_forward(
                        camTag.yaw, camTag.pitch,
                        steer_frame_of(&stack.layer(reg.get<Transform>(player).layer)
                                            .gravity()));
                    const float reach = 1.0f + consoleCtx.carveRadius;
                    CarveOp op;
                    op.x = ppos.x + fwd.x * reach;
                    op.y = ppos.y + fwd.y * reach;
                    op.z = ppos.z + fwd.z * reach;
                    op.radius = consoleCtx.carveRadius;
                    op.power =
                        static_cast<std::uint16_t>(consoleCtx.carvePower);
                    // Seed = sim tick: the op replays bit-identically from the
                    // command stream, and the next swing is a fresh roll.
                    op.seed = static_cast<std::uint32_t>(simTick);
                    consoleCtx.carveRadius = 0.0f;
                    const auto ctSite = std::chrono::steady_clock::now();
                    const auto ct0 = std::chrono::steady_clock::now();
                    const std::int32_t removed =
                        carve_sphere(stack.layer(activeLayer), op,
                                     carveScratch, carveResult);
                    g_carveT.sphereMs += carve_ms_since(ct0);
                    if (removed > 0) {
                        carve_settle(op.seed);
                        g_carveT.siteMs += carve_ms_since(ctSite);
                    }

                }
                if (interactWanted) {
                    interactWanted = false;
                    if (reg.valid(player) &&
                        g_focus.what == game::Focus::What::Portal) {
                        interactWanted = false;
                    } else if (reg.valid(player)) {
                        const vec3 ppos = reg.get<Transform>(player).pos;
                        bool handled = false;

                        const bool aimedEnt =
                            g_focus.what == game::Focus::What::Entity &&
                            reg.valid(g_focus.entity);
                        const Entity aimed =
                            aimedEnt ? g_focus.entity : entt::null;

                        {
                            if (aimedEnt &&
                                g_focus.kind == game::InteractKind::Corpse &&
                                reg.all_of<game::Corpse>(aimed)) {
                                handled = true;
                                lootEntity = aimed;
                                lootIsCorpse = true;
                                lootIsBarter = false;
                                shell.window = UiWindow::Inventory;
                                input.set_mouselook(false);
                                SDL_SetWindowRelativeMouseMode(window, false);
                                game::noise_publish(
                                    noiseField, activeLayer, ppos,
                                    game::sound_noise(game::SoundRow::CorpseSearch), 0);
                            }
                        }

                        if (!handled) {
                            const Entity bestBox =
                                (aimedEnt &&
                                 g_focus.kind == game::InteractKind::Crate &&
                                 reg.all_of<game::Container>(aimed))
                                    ? aimed
                                    : entt::null;
                            const game::CondId lock =
                                bestBox != entt::null
                                    ? game::container_lock(reg, bestBox)
                                    : game::kNoCond;
                            if (bestBox != entt::null &&
                                !game::cond_eval({.view = &condView, .self = player,
                                                  .item = game::need_item_of(reg, bestBox)},
                                                 lock)) {
                                handled = true;
                                std::snprintf(deedNote, sizeof deedNote, "Заперто.");
                                deedNoteAt = simTick;
                                std::fprintf(stderr, "[замок] отказ: условие %s ложно\n",
                                             game::kCondIds[lock]);
                            } else if (bestBox != entt::null) {
                                handled = true;
                                if (lock != game::kNoCond)
                                    std::fprintf(stderr, "[замок] открыт: условие %s\n",
                                                 game::kCondIds[lock]);
                                lootEntity = bestBox;
                                lootIsCorpse = false;
                                lootIsBarter = false;
                                shell.window = UiWindow::Inventory;
                                input.set_mouselook(false);
                                SDL_SetWindowRelativeMouseMode(window, false);
                                game::noise_publish(noiseField, activeLayer,
                                                    g_focus.pos,
                                                    game::sound_noise(
                                                        game::SoundRow::CrateOpen),
                                                    0);
                            }
                        }

                        if (!handled && activeLayer != kInvalidLayer) {
                            if (aimedEnt &&
                                g_focus.kind == game::InteractKind::Npc &&
                                reg.all_of<game::NpcRef>(aimed)) {
                                const game::NpcId cid =
                                    reg.get<game::NpcRef>(aimed).id;
                                if (pool.valid(cid) && pool.alive(cid)) {
                                    handled = true;
                                    conv_leave_table();
                                    convEntity = aimed;
                                    convNpc = cid;
                                    convUi.sel = 0;
                                    convAnswerWanted = -1;
                                    game::ConvContext cc = conv_ctx();
                                    if (game::conv_enter(cc, game::kVerbSocial, convState)) {
                                        shell.window = UiWindow::Conversation;
                                        sync_mouse_capture(false);
                                    }
                                    conv_log("вход");
                                }
                            }
                        }

                        if (!handled && activeLayer != kInvalidLayer) {
                        if (!handled && aimedEnt &&
                            g_focus.kind == game::InteractKind::LiftCall) {
                            const auto* dr = reg.try_get<game::DoorRef>(aimed);
                            if (dr && dr->group < doors.list.size()) {
                                game::door_open(stack.layer(activeLayer),
                                                doors.list[dr->group],
                                                doorDirty);
                                handled = true;
                                std::fprintf(stderr,
                                             "[lift] called — door group %u "
                                             "opens\n", dr->group);
                            } else {
                                std::fprintf(stderr,
                                             "[lift] LiftCall БЕЗ DoorRef — "
                                             "дефект обвеса\n");
                            }
                        }
                        if (!handled && aimedEnt) {
                            const auto* ia = reg.try_get<game::Interactable>(aimed);
                            if (ia != nullptr &&
                                game::interact_craft_station(ia->row) !=
                                    game::kNoInteract) {
                                shell.window = UiWindow::Craft;
                                sync_mouse_capture(false);
                                handled = true;
                            }
                        }
                        if (!handled && aimedEnt &&
                            g_focus.kind == game::InteractKind::Teller) {
                            tellerEntity = aimed;
                            shell.window = UiWindow::Teller;
                            sync_mouse_capture(false);
                            handled = true;
                        }
                        if (!handled && aimedEnt &&
                            g_focus.kind == game::InteractKind::LiftPanel) {
                            shell.toggle(UiWindow::Elevator);
                            sync_mouse_capture(shell.playing() &&
                                               shell.window == UiWindow::None &&
                                               !showConsole);
                            handled = true;
                        }
                        if (!handled && aimedEnt &&
                            reg.all_of<game::Pickup>(aimed)) {
                            if (const auto* nrk =
                                    reg.try_get<game::NpcRef>(player)) {
                                if (pool.valid(nrk->id)) {
                                    const game::PickupTakeResult pr =
                                        game::pickup_take(reg, pool, bus,
                                                          aimed, nrk->id,
                                                          simTick);
                                    if (pr.placed > 0)
                                        // Подобранный бронежилет обязан
                                        // защищать ([combat.h] sync_armour).
                                        game::sync_armour(reg, pool, player);
                                    handled = true;
                                }
                            }
                        }

                        }


                        if (!handled && aimedEnt &&
                            g_focus.kind == game::InteractKind::Serve &&
                            activeLayer != kInvalidLayer) {
                            handled = true;
                            const auto* nrF = reg.try_get<game::NpcRef>(player);
                            const auto* ia = reg.try_get<game::Interactable>(aimed);
                            if (nrF != nullptr && pool.valid(nrF->id) &&
                                ia != nullptr) {
                                const game::ServeCtx sc{
                                    reg, pool, floorRooms, &bus, simTick,
                                    &stack.layer(activeLayer), &excretedCells};
                                const game::VerbId v =
                                    game::serve_interact_verb(ia->row);
                                deed_say(game::serve_start(
                                             sc, player, nrF->id, ppos, v,
                                             game::kInvalidItem, serveTick),
                                         v);
                            }
                        }
                        if (!handled && activeLayer != kInvalidLayer) {
                            if (const game::NetworkField* nf = nav.network();
                                nf != nullptr && nf->built()) {
                                const std::uint16_t swId =
                                    game::network_find_switch_near(
                                        *nf, ppos, 2.5f, game::NetworkDomain::Power);
                                if (swId != game::kNoNetworkNode &&
                                    swId < nf->nodes.size()) {
                                    const bool wasEnabled = nf->nodes[swId].enabled != 0u;
                                    if (nav.set_network_node_enabled(
                                            swId, !wasEnabled, simTick)) {
                                        handled = true;
                                        std::snprintf(
                                            deedNote, sizeof deedNote, "%s",
                                            wasEnabled ? "Щиток: линия обесточена"
                                                       : "Щиток: питание подано");
                                        deedNoteAt = simTick;
                                        game::lamp_levels_step(
                                            reg, activeLayer, g_lampTable,
                                            nav.network(), simTick);
                                        game::noise_publish(
                                            noiseField, activeLayer, ppos,
                                            game::sound_noise(game::SoundRow::Door), 0);
                                    }
                                }
                            }
                        }
                    }
                }
                if (shell.window != UiWindow::Conversation && reg.valid(convState.session))
                    conv_leave_table();
                if (convAnswerWanted >= 0) {
                    const int pick = convAnswerWanted;
                    convAnswerWanted = -1;
                    if (shell.window == UiWindow::Conversation &&
                        reg.valid(player) && reg.valid(convEntity)) {
                        game::ConvContext cc = conv_ctx();
                        game::ConvOption opts[game::kConvMaxOptions];
                        const std::size_t n =
                            game::conv_options(cc, convState, opts, game::kConvMaxOptions);
                        const char* label =
                            static_cast<std::size_t>(pick) < n ? opts[pick].label : "?";
                        const game::ConvStep step =
                            game::conv_choose(cc, convState, static_cast<std::size_t>(pick));
                        const char* said = game::dialogue_said_name(step.door, step.program,
                                                                    step.move, step.said);
                        char door[64];
                        conv_door_label(step, door, sizeof door);
                        std::fprintf(stderr,
                                     "[разговор] t=%llu ответ %d «%s»: %s, дверь %s%s%s\n",
                                     static_cast<unsigned long long>(simTick), pick + 1, label,
                                     step.chosen ? "исполнен" : "ОТКАЗ — такого ответа в меню нет",
                                     door, said[0] ? ", итог " : "", said);
                        if (step.chosen) {
                            convUi.sel = 0;
                            if (step.shell == game::ConvShell::Barter) {
                                lootEntity = convEntity;
                                lootIsCorpse = false;
                                lootIsBarter = true;
                                barterOffer = game::BarterOffer{};
                                shell.window = UiWindow::Inventory;
                            } else if (convState.node == game::kNoDialogue) {
                                shell.close_window();
                                sync_mouse_capture(shell.playing() && !showConsole);
                            }
                            conv_log("узел");
                        }
                    } else {
                        std::fprintf(stderr,
                                     "[разговор] t=%llu ответ %d: разговор не открыт\n",
                                     static_cast<unsigned long long>(simTick), pick + 1);
                    }
                }
                if (reliefWanted || useItemWanted != game::kInvalidItem) {
                    const bool relief = reliefWanted;
                    const game::ItemId useItem = useItemWanted;
                    reliefWanted = false;
                    useItemWanted = game::kInvalidItem;
                    const auto* nrU = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrU != nullptr && pool.valid(nrU->id) &&
                        activeLayer != kInvalidLayer) {
                        const vec3 up = reg.get<Transform>(player).pos;
                        const game::ServeCtx sc{reg, pool, floorRooms, &bus,
                                                simTick, &stack.layer(activeLayer),
                                                &excretedCells};
                        if (relief)
                            deed_say(game::serve_start(sc, player, nrU->id, up,
                                                       game::kVerbToilet,
                                                       game::kInvalidItem,
                                                       serveTick),
                                     game::kVerbToilet);
                        if (useItem != game::kInvalidItem) {
                            const game::VerbId v = game::serve_item_verb(useItem);
                            if (v < game::kVerbCount) {
                                deed_say(game::serve_start(sc, player, nrU->id,
                                                           up, v, useItem,
                                                           serveTick),
                                         v);
                            } else if (game::craft_source_for_item(useItem) !=
                                       game::kCraftSourceCount) {
                                const game::LearnResult lr = game::craft_learn_from_item(
                                    crafting, pool.inventory(nrU->id), useItem);
                                recipesLearned += lr.learned;
                                std::fprintf(stderr,
                                             "[крафт] чертёж %s: источник %s, выучено %u, израсходован %d, известно %u\n",
                                             game::item_name(useItem),
                                             lr.source < game::kCraftSourceCount
                                                 ? game::kCraftSourceIds[lr.source]
                                                 : "нет",
                                             static_cast<unsigned>(lr.learned),
                                             lr.consumed ? 1 : 0,
                                             game::craft_known_count(crafting));
                                if (lr.source < game::kCraftSourceCount) {
                                    std::snprintf(deedNote, sizeof deedNote, "%s +%u",
                                                  game::kCraftSourceText[lr.source],
                                                  static_cast<unsigned>(lr.learned));
                                    deedNoteAt = simTick;
                                }
                            }
                        }
                    }
                }
                if (pendingCraftReq.kind != CraftUiRequest::Kind::None) {
                    const CraftUiRequest creq = pendingCraftReq;
                    pendingCraftReq = CraftUiRequest{};
                    const auto* nrC = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrC != nullptr && pool.valid(nrC->id)) {
                        const game::InteractId bench = craft_station_under_aim();
                        game::Inventory& cinv = pool.inventory(nrC->id);
                        if (creq.kind == CraftUiRequest::Kind::Craft) {
                            const game::ItemId id = game::item_of_row(creq.recipeId);
                            if (game::item_valid(id)) {
                                const char* itemName = game::item_name(id);
                                const char* stName = bench == game::kNoInteract
                                                         ? "Голыми руками"
                                                         : game::interact_def(bench).prompt;
                                for (std::uint8_t q = 0; q < creq.count; ++q) {
                                    const game::CraftResult res =
                                        game::craft_item(crafting, cinv, id, bench);
                                    std::fprintf(stderr,
                                                 "[крафт] сборка %s у «%s»: %s, списано %u\n",
                                                 itemName, stName,
                                                 game::craft_fail_text(res.fail), res.spent);
                                    if (res.fail == game::CraftFail::None) {
                                        ++crafted;
                                        game::sync_armour(reg, pool, player);
                                    } else {
                                        break;
                                    }
                                }
                            }
                        } else if (creq.kind == CraftUiRequest::Kind::Disassemble &&
                                   creq.slot < game::kInvSlots) {
                            const game::Equipped* ceq = reg.try_get<game::Equipped>(player);
                            const bool isEquipped = ceq && game::equip_holds(*ceq, creq.slot);
                            const game::ItemId scrapItem = cinv.slots[creq.slot].item;
                            if (!isEquipped && game::item_valid(scrapItem)) {
                                const game::DisassembleResult dres = game::craft_disassemble(
                                    crafting, cinv, static_cast<int>(creq.slot), bench,
                                    static_cast<std::uint32_t>(simTick));
                                char axes[160] = "";
                                int at = 0;
                                for (std::size_t i = 0; i < game::kCraftMaterials; ++i)
                                    if (dres.yield[i] != 0 && at >= 0 &&
                                        static_cast<std::size_t>(at) < sizeof axes)
                                        at += std::snprintf(
                                            axes + at,
                                            sizeof axes - static_cast<std::size_t>(at),
                                            " %s+%u", game::kCraftAxisIds[i], dres.yield[i]);
                                const char* stName = bench == game::kNoInteract
                                                         ? "Голыми руками"
                                                         : game::interact_def(bench).prompt;
                                std::fprintf(stderr,
                                             "[крафт] разбор %s (%d ₽) у «%s»: %s, выход %u:%s\n",
                                             game::item_name(scrapItem),
                                             game::item_def(scrapItem).value,
                                             stName, game::craft_fail_text(dres.fail),
                                             dres.total, axes);
                                if (dres.fail == game::CraftFail::None) {
                                    ++scrapped;
                                    game::sync_armour(reg, pool, player);
                                }
                            }
                        }
                    }
                }
                if (pendingBarter.armed) {
                    const BarterUiPending bq = pendingBarter;
                    pendingBarter = BarterUiPending{};
                    const auto* nrB = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrB != nullptr && pool.valid(nrB->id) && pool.valid(bq.theirId) &&
                        pool.alive(bq.theirId)) {
                        game::Inventory& pinv = pool.inventory(nrB->id);
                        game::Inventory& tinv = pool.inventory(bq.theirId);
                        const game::Equipped* peq = reg.try_get<game::Equipped>(player);
                        const game::Equipped* teq = reg.valid(bq.partner)
                                                        ? reg.try_get<game::Equipped>(bq.partner)
                                                        : nullptr;
                        char lots[2][256] = {};
                        for (int sdi = 0; sdi < 2; ++sdi) {
                            const game::BarterSide sd = static_cast<game::BarterSide>(sdi);
                            const game::Inventory& inv = sdi == 0 ? pinv : tinv;
                            const game::Equipped* invEq = sdi == 0 ? peq : teq;
                            int at = 0;
                            for (int i = 0; i < game::kInvSlots; ++i) {
                                const std::uint16_t n =
                                    game::barter_offered(bq.offer, sd, inv, invEq, i);
                                if (n == 0 || at < 0 || at >= 200) continue;
                                at += std::snprintf(lots[sdi] + at, sizeof lots[sdi] - at,
                                                    "%s%s×%u", at ? ", " : "",
                                                    game::item_name(inv.slots[i].item), n);
                            }
                        }
                        const game::BarterPreview bpv = game::barter_preview(
                            pinv, peq, tinv, teq, bq.offer, bq.terms, bq.credit);
                        const game::BarterPreview done = game::barter_commit(
                            pinv, peq, tinv, teq, bq.offer, bq.terms, bq.credit);
                        char who[128];
                        npc_title(pool, bq.theirId, who, sizeof who);
                        std::fprintf(
                            stderr,
                            "[торг] t=%llu %s | взял: %s | дал: %s | взять %lld дать %lld, "
                            "в счёт долга %lld из %lld | %s\n",
                            static_cast<unsigned long long>(simTick), who,
                            lots[1][0] ? lots[1] : "—", lots[0][0] ? lots[0] : "—",
                            static_cast<long long>(done.takeCost),
                            static_cast<long long>(done.givePay),
                            static_cast<long long>(done.creditUsed),
                            static_cast<long long>(bq.credit),
                            done.ok                 ? "подписана"
                            : !done.anyMarked       ? "отказ: весы пусты"
                            : bpv.ok                ? "отказ: нет места в сумке"
                                                    : "отказ: не хватает");
                        if (done.ok) {
                            const game::NpcHandle me =
                                game::npc_ref_current(pool, *nrB)
                                    ? game::npc_handle(nrB->id, nrB->gen)
                                    : game::kInvalidHandle;
                            game::desire_settle(g_desires, pool.handle(bq.theirId), me,
                                                done.creditUsed);
                            barterOffer = game::BarterOffer{};
                            game::sync_armour(reg, pool, player);
                            if (reg.valid(bq.partner)) game::sync_armour(reg, pool, bq.partner);
                        } else if (bpv.ok) {
                            std::snprintf(deedNote, sizeof deedNote,
                                          "Сделка не прошла: нет места в сумке");
                            deedNoteAt = simTick;
                        }
                    }
                }
                if (pendingRepairSlot >= 0) {
                    const int rslot = pendingRepairSlot;
                    const game::InteractId rstation = pendingRepairStation;
                    pendingRepairSlot = -1;
                    const auto* nrR = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrR != nullptr && pool.valid(nrR->id) && rslot < game::kInvSlots) {
                        game::Inventory& pinv = pool.inventory(nrR->id);
                        const game::RepairResult rr =
                            game::craft_repair_item(crafting, pinv, rslot, rstation);
                        char line[128];
                        if (rr.ok) {
                            std::snprintf(line, sizeof line,
                                          "repair: %s %u -> %u (cost %u)",
                                          game::item_name(pinv.slots[rslot].item),
                                          rr.chargeBefore, rr.chargeMax, rr.costTotal);
                            std::snprintf(deedNote, sizeof deedNote,
                                          "Починено: %s (%u -> %u)",
                                          game::item_name(pinv.slots[rslot].item),
                                          rr.chargeBefore, rr.chargeMax);
                        } else {
                            std::snprintf(line, sizeof line, "repair: %s",
                                          game::craft_fail_text(rr.fail));
                            std::snprintf(deedNote, sizeof deedNote,
                                          "Ремонт отклонён: %s",
                                          game::craft_fail_text(rr.fail));
                        }
                        deedNoteAt = simTick;
                        consoleLog.push_back(line);
                        std::fprintf(stderr, "[крафт] %s\n", line);
                        if (rr.ok) game::sync_armour(reg, pool, player);
                    }
                }
                if (pendingTeller.depositAll || pendingTeller.withdraw) {
                    const TellerUiRequest tq = pendingTeller;
                    pendingTeller = TellerUiRequest{};
                    const auto* nrT = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrT != nullptr && pool.valid(nrT->id)) {
                        game::Inventory& binv = pool.inventory(nrT->id);
                        std::int32_t& account = pool.account(nrT->id);
                        if (tq.depositAll) {
                            const std::int32_t in = game::teller_deposit_cash(binv, account);
                            if (in > 0)
                                std::snprintf(deedNote, sizeof deedNote,
                                              "Принято на счёт: %d руб.", in);
                            deedNoteAt = simTick;
                        }
                        if (tq.withdraw) {
                            const std::int32_t out =
                                game::teller_withdraw_cash(binv, account, tq.withdrawAmount);
                            if (out > 0)
                                std::snprintf(deedNote, sizeof deedNote,
                                              "Выдано наличкой: %d руб.", out);
                            else
                                std::snprintf(deedNote, sizeof deedNote,
                                              "Выдавать нечего либо некуда.");
                            deedNoteAt = simTick;
                        }
                    }
                }
                std::int16_t preHp = 0, preMax = 0;
                if (reg.valid(player))
                    game::entity_health(reg, pool, player, preHp, preMax);

                game::HandVerb verbL = game::HandVerb::Swing;
                game::HandVerb verbR = game::HandVerb::Swing;
                if (reg.valid(player))
                    if (const auto* nrg = reg.try_get<game::NpcRef>(player))
                        if (pool.valid(nrg->id)) {
                            const game::Equipped* peq =
                                reg.try_get<game::Equipped>(player);
                            if (peq)
                                for (int hr = 0; hr < 2; ++hr) {
                                    const game::ItemId hi =
                                        game::equipped_hand(
                                            pool.inventory(nrg->id), *peq,
                                            hr == 1);
                                    (hr ? verbR : verbL) = game::hand_verb(hi);
                                }
                        }
                const bool handsLive = shell.playing() &&
                                       shell.window == UiWindow::None &&
                                       !showConsole;
                if (!handsLive) {
                    attackHeld = false;
                    rmbHeld = false;
                }
                const bool handL =
                    handsLive && (attackHeld || input.hand_left_held());
                const bool handR =
                    handsLive && (rmbHeld || input.hand_right_held());
                const bool throwHandL = verbL == game::HandVerb::Throw &&
                                        handL && shell.playing();
                const bool throwHandR = verbR == game::HandVerb::Throw &&
                                        handR && shell.playing();
                bool carriedL = false, carriedR = false;
                for (auto ce : reg.view<CarriedBy>()) {
                    const auto& cb = reg.get<CarriedBy>(ce);
                    if (cb.carrier != player) continue;
                    (cb.hand != 0 ? carriedR : carriedL) = true;
                }
                combatCarves.clear();
                if (reg.valid(player) && shell.playing() && (handL || handR))
                    game::hand_trigger(
                        reg, player, simTick,
                        static_cast<std::uint8_t>((handL ? 1u : 0u) |
                                                  (handR ? 2u : 0u)));
                game::ranged_step(reg, pool, activeLayer, kSimDt, simTick,
                                  &stack.layer(activeLayer).gravity(),
                                  &boiWindow);
                game::hand_switch_step(reg, pool, simTick);
                game::player_throw_step(reg, pool, activeLayer, throwHandL,
                                        throwHandR, throwWanted, simTick,
                                        &stack.layer(activeLayer).gravity());
                throwWanted = false;
                const auto profCombatT0 = prof_now();
                const game::StainSink woundStain{&stack.layer(activeLayer), &stainDirty};
                game::SwingLog swingLog;
                game::swing_step(reg, pool, &bus, activeLayer, simTick,
                                 &stack.layer(activeLayer).grid(), &combatCarves,
                                 &particleBursts,
                                 &stack.layer(activeLayer).gravity(), &boiWindow,
                                 &woundStain, &swingLog);
                for (std::uint32_t si = 0; si < swingLog.count; ++si) {
                    const game::SwingRecord& sr = swingLog.rec[si];
                    if (sr.self != player) continue;
                    char who[64] = "стена (карв)";
                    if (sr.target != entt::null && reg.valid(sr.target)) {
                        if (const auto* tm = reg.try_get<game::MobRef>(sr.target))
                            std::snprintf(who, sizeof who, "%s",
                                          game::mob_token(static_cast<game::MobKind>(tm->kind)));
                        else if (const auto* tn = reg.try_get<game::NpcRef>(sr.target);
                                 tn != nullptr && pool.valid(tn->id))
                            std::snprintf(who, sizeof who, "житель #%u (%s)",
                                          static_cast<unsigned>(tn->id),
                                          game::faction_name(static_cast<game::Faction>(
                                              pool.faction(tn->id) % game::kFactionCount)));
                    }
                    std::fprintf(stderr,
                                 "[zamah] t=%llu рука %s %s → %s, урон %d%s | заслонено %u\n",
                                 static_cast<unsigned long long>(simTick),
                                 sr.right ? "ПКМ" : "ЛКМ",
                                 sr.item != game::kInvalidItem ? game::item_name(sr.item)
                                                               : "кулак",
                                 who, static_cast<int>(sr.dmg), sr.lethal ? " насмерть" : "",
                                 static_cast<unsigned>(sr.blocked));
                }
                // сброс пропа — после замаха: клик, выпустивший ношу, той же рукой не бьёт
                {
                    static bool prevAtk = false, prevRmb = false;
                    const bool atkEdge = handL && !prevAtk;
                    const bool rmbEdge = handR && !prevRmb;
                    prevAtk = handL;
                    prevRmb = handR;
                    if (shell.playing() && (carriedL || carriedR) &&
                        reg.valid(player)) {
                        const auto& pcam = reg.get<Controller>(player);
                        const vec3 pfwd = camera_forward(
                            pcam.yaw, pcam.pitch,
                            steer_frame_of(
                                &stack.layer(reg.get<Transform>(player).layer)
                                     .gravity()));
                        if (carriedL && atkEdge)
                            game::drop_carried(reg, player, pfwd, 6.0f, 0);
                        if (carriedR && rmbEdge)
                            game::drop_carried(reg, player, pfwd, 6.0f, 1);
                    }
                }
                meleeHits += game::mob_attack_step(reg,
                                   stack.layer(activeLayer).grid(),
                                   pool, bus, activeLayer, simTick,
                                   &particleBursts,
                                   &stack.layer(activeLayer).gravity(),
                                   &woundStain, &boiWindow);
                const std::uint32_t propDetachedBeforeShots =
                    bus.cycle_count(game::EventType::PropDetached);
                meleeHits += game::projectile_step(
                    reg, pool, bus, stack, activeLayer, kSimDt, simTick,
                    &combatCarves, &stainDirty,
                    &particleBursts, &noiseField, &excretedCells, &boiWindow);
                // Фитили проп-зарядов: граната и взорвавшиеся сосуды рвут
                // через единый detonate() и проливают/рушат проп.
                meleeHits += game::charge_step(reg, pool, stack, activeLayer,
                                               simTick, &combatCarves,
                                               &particleBursts, &noiseField,
                                               &bus, &excretedCells);
                prof_add(kProfCombat, profCombatT0);
                if (bus.cycle_count(game::EventType::PropDetached) >
                    propDetachedBeforeShots)
                    propPassNeedsRebuild = true;
                static const bool carveDbg =
                    std::getenv("GIGA_CARVE_DBG") != nullptr;
                if (carveDbg &&
                    (combatCarves.count > 0 || combatCarves.droppedFull > 0 ||
                     combatCarves.droppedDegenerate > 0 ||
                     combatCarves.clampedRadius > 0)) {
                    std::fprintf(stderr,
                                 "[carve] proposals=%u dropped_full=%u "
                                 "dropped_degen=%u clamped=%u\n",
                                 static_cast<unsigned>(combatCarves.count),
                                 static_cast<unsigned>(combatCarves.droppedFull),
                                 static_cast<unsigned>(combatCarves.droppedDegenerate),
                                 static_cast<unsigned>(combatCarves.clampedRadius));
                }
                if (combatCarves.count > 0) {
                    for (std::uint8_t ci = 0; ci < combatCarves.count; ++ci) {
                        const game::CarveProposal& pr = combatCarves.items[ci];
                        const auto ctSite = std::chrono::steady_clock::now();
                        const auto ct0 = std::chrono::steady_clock::now();
                        // Карв, затем продукт взрыва — порядок держит одна
                        // функция ([combat.h] apply_carve_proposal).
                        const game::CarveApplied ap = game::apply_carve_proposal(
                            stack.layer(activeLayer), pr, carveScratch,
                            carveResult, excretedCells);
                        const std::int32_t removed = ap.removed;
                        g_carveT.sphereMs += carve_ms_since(ct0);
                        if (pr.pourAtoms > 0)
                            std::fprintf(stderr,
                                         "[взрыв] продукт mat=%u: налито %d из "
                                         "%u атомов после карва\n",
                                         static_cast<unsigned>(pr.pourMat),
                                         ap.poured,
                                         static_cast<unsigned>(pr.pourAtoms));
                        if (removed > 0) {
                            carve_settle(pr.seed);
                            std::fprintf(stderr,
                                         "[carve] COMBAT removed=%d power=%u "
                                         "r=%.2f at (%.1f,%.1f,%.1f)\n",
                                         removed,
                                         static_cast<unsigned>(pr.power),
                                         pr.radius, pr.x, pr.y, pr.z);
                            g_carveT.siteMs += carve_ms_since(ctSite);
                        }
                    }
                    combatCarves.clear();
                }
                if ((simTick % 50u) == 0u && !dripEmitters.empty() &&
                    verletPass.sim_ready()) {
                    static std::vector<gpu::GpuParticle> dripTmp;
                    dripTmp.clear();
                    const game::ParticleDef& dripDef =
                        game::particle_def(game::particle_row("drip"));
                    for (std::size_t i = 0; i < dripEmitters.size(); ++i)
                        pack_particles(dripTmp, dripEmitters[i],
                                       vec3{0.0f, 0.0f, -0.2f}, dripDef,
                                       vec3{dripDef.r, dripDef.g, dripDef.b}, 1,
                                       static_cast<std::uint32_t>(simTick) ^
                                           static_cast<std::uint32_t>(i));
                    verletPass.spawn_particles(dripTmp.data(),
                                       static_cast<std::uint32_t>(
                                           dripTmp.size()));
                }
                static const char* particleDbg =
                    std::getenv("GIGA_PARTICLE_DBG");
                if (particleDbg != nullptr && (simTick % 15u) == 0u &&
                    reg.valid(player)) {
                    int dk = std::atoi(particleDbg);
                    if (dk < 0 || dk >= game::kParticleKindCount)
                        dk = static_cast<int>(game::particle_row("spark"));
                    const auto& camT = reg.get<Controller>(player);
                    const vec3 fw = camera_forward(
                        camT.yaw, camT.pitch,
                        steer_frame_of(&stack.layer(reg.get<Transform>(player).layer)
                                            .gravity()));
                    const vec3 pp = reg.get<Transform>(player).pos;
                    particleBursts.push(
                        vec3{pp.x + fw.x * 3.0f, pp.y + fw.y * 3.0f,
                             pp.z + 1.2f + fw.z * 3.0f},
                        vec3{0.0f, 0.0f, 1.0f},
                        static_cast<game::ParticleKind>(dk), 12,
                        material_row("rust"),
                        static_cast<std::uint32_t>(simTick));
                }
                if (gpu::particle_pin_active())
                    particleBursts.clear();
                else
                    drain_particle_bursts(verletPass, particleBursts);
                static bool particlePinInjected = false;
                if (gpu::particle_pin_active() && !particlePinInjected &&
                    reg.valid(player)) {
                    particlePinInjected = true;
                    static std::vector<gpu::GpuParticle> pinTmp;
                    pinTmp.clear();
                    const vec3 pp = reg.get<Transform>(player).pos;
                    const auto& def = game::kParticleTable[static_cast<int>(
                        game::particle_row("debris"))];
                    pack_particles(pinTmp,
                                   vec3{pp.x, pp.y, pp.z + 1.2f},
                                   vec3{0.0f, 0.0f, 1.0f}, def,
                                   kMaterial[material_row("rust")], 64,
                                   0xC0FFEEu);
                    verletPass.spawn_particles(pinTmp.data(),
                                       static_cast<std::uint32_t>(
                                           pinTmp.size()));
                }




                if (const auto* earTr =
                        reg.valid(player) ? reg.try_get<Transform>(player)
                                          : nullptr;
                    earTr != nullptr && earTr->layer == activeLayer) {
                    if (simTick - speechAt >= game::kSpeechCooldownTicks) {
                        const game::NpcId talker = game::nearest_speaker(
                            reg, activeLayer, earTr->pos, player);
                        if (talker != game::kInvalidNpc) {
                            const game::SpeechContext sc = game::speech_context(
                                reg, pool, talker, samosbor.phase);
                            speechLine = game::speech_say(
                                speechMem, pool, talker, sc,
                                static_cast<std::uint32_t>(
                                    simTick / game::kSpeechCooldownTicks),
                                &speechSit);
                            speechAt = simTick;
                        }
                    }
                    if (simTick - rumourAt >= game::kOverhearCooldownTicks) {
                        const game::NpcId sp = game::nearest_speaker(
                            reg, activeLayer, earTr->pos, player);
                        if (sp != game::kInvalidNpc) {
                            const game::Rumour ru = game::rumour_for(
                                reg, pool, sp, activeLayer, currentFloor,
                                samosbor);
                            if (game::rumour_text(ru, rumourLine,
                                                  sizeof(rumourLine)))
                                rumourAt = simTick;
                        }
                    }
                }
                const auto profNeedsT0 = prof_now();
                encumbrance = game::encumbrance_step(reg, pool, activeLayer, kSimDt,
                                                     simTick, &noiseField,
                                                     &activeWorld);
                runPaidVisits += encumbrance.running;
                needs = game::needs_step(reg, pool, activeLayer, kSimDt,
                                         &bus, simTick,
                                         &stack.layer(activeLayer),
                                         &excretedCells);
                prof_add(kProfNeeds, profNeedsT0);
                needsHpLost += needs.hpLost;
                voidPuddlesTotal += needs.puddles;
                crowdDead += needs.crowdKilled;
                serveBeganTotal += serveTick.began;
                serveAppliedTotal += serveTick.applied;
                serveReliefTotal += serveTick.reliefSum;
                for (std::size_t v = 0; v < game::kVerbCount; ++v)
                    serveByVerbTotal[v] += serveTick.byVerb[v];
                if (aiCfg.enabled && lastAimemLogTick == simTick)
                    std::fprintf(stderr,
                                 "[needs] tick=%llu bodies=%u "
                                 "crowd_dead_total=%u лужи_слива=%llu | деяний=%llu "
                                 "эффектов=%llu "
                                 "Σутолено=%.0f | сон=%llu еда=%llu питьё=%llu "
                                 "сортир=%llu\n",
                                 static_cast<unsigned long long>(simTick),
                                 needs.bodies, crowdDead,
                                 static_cast<unsigned long long>(voidPuddlesTotal),
                                 static_cast<unsigned long long>(serveBeganTotal),
                                 static_cast<unsigned long long>(serveAppliedTotal),
                                 serveReliefTotal,
                                 static_cast<unsigned long long>(
                                     serveByVerbTotal[game::kVerbSleep]),
                                 static_cast<unsigned long long>(
                                     serveByVerbTotal[game::kVerbEat]),
                                 static_cast<unsigned long long>(
                                     serveByVerbTotal[game::kVerbDrink]),
                                 static_cast<unsigned long long>(
                                     serveByVerbTotal[game::kVerbToilet]));
                if (reg.valid(player)) {
                    if (const auto* pm0 =
                            reg.try_get<game::PlayerMelee>(player))
                        kills = pm0->kills;
                }
                game::loot_dead_mobs(reg, activeLayer, currentFloor,
                                     static_cast<std::uint32_t>(simTick));
                // ONE death point per tick, after everything that can deal damage
                // (combat.h). Nothing else in the tree destroys a damaged entity.
                if (reg.valid(player) && reg.all_of<game::Dead>(player)) {
                    const game::DeathCause dc = game::death_cause(
                        reg, player, reg.get<const game::Dead>(player));
                    if (dc == game::DeathCause::World &&
                        game::samosbor_active(samosbor)) {
                        lastPlayerDeathCause = DeathScreenCause::Samosbor;
                    } else {
                        switch (dc) {
                        case game::DeathCause::Attrition:
                            lastPlayerDeathCause = DeathScreenCause::Attrition;
                            break;
                        case game::DeathCause::World:
                            lastPlayerDeathCause = DeathScreenCause::World;
                            break;
                        case game::DeathCause::Monster:
                            lastPlayerDeathCause = DeathScreenCause::Monster;
                            break;
                        case game::DeathCause::Human:
                            lastPlayerDeathCause = DeathScreenCause::Human;
                            break;
                        case game::DeathCause::Resident:
                            lastPlayerDeathCause = DeathScreenCause::Resident;
                            break;
                        case game::DeathCause::Unknown:
                        case game::DeathCause::Count:
                            lastPlayerDeathCause = DeathScreenCause::Unknown;
                            break;
                        }
                    }
                }
                deaths += game::finalize_deaths(reg, stack, pool, bus, simTick,
                                                &g_deathCauses);
                if (simTick % 250u == 0u) {
                    std::uint32_t total = 0;
                    for (std::size_t i = 0; i < game::kDeathCauseCount; ++i)
                        total += g_deathCauses.resident[i] +
                                 g_deathCauses.mob[i];
                    if (total != g_deathCausesPrinted) {
                        g_deathCausesPrinted = total;
                        std::fprintf(stderr, "[smert] tick=%llu этаж=%d |",
                                     static_cast<unsigned long long>(simTick),
                                     currentFloor);
                        std::fprintf(stderr, " ЖИТЕЛИ:");
                        for (std::size_t i = 0; i < game::kDeathCauseCount; ++i)
                            std::fprintf(stderr, " %s=%u",
                                         game::kDeathCauseRows[i].name,
                                         g_deathCauses.resident[i]);
                        std::fprintf(stderr, " | МОНСТРЫ:");
                        for (std::size_t i = 0; i < game::kDeathCauseCount; ++i)
                            std::fprintf(stderr, " %s=%u",
                                         game::kDeathCauseRows[i].name,
                                         g_deathCauses.mob[i]);
                        std::fprintf(stderr, "\n");
                    }
                    const game::BoiCensus bc =
                        game::boi_census(reg, pool, activeLayer);
                    std::uint32_t feudPairs = 0, feudPairsBase = 0;
                    for (std::uint8_t a = 0; a < game::kRelFactionCount; ++a)
                        for (std::uint8_t b = a + 1; b < game::kRelFactionCount; ++b) {
                            feudPairs += factionRel.hostile(a, b) ? 1u : 0u;
                            feudPairsBase +=
                                game::kBaseFactionMatrix.hostile(a, b) ? 1u : 0u;
                        }
                    std::fprintf(stderr,
                                 "[boi] tick=%llu этаж=%d жителей %u | видят врага "
                                 "%u, решили бой %u | ствол с патронами %u, пустой "
                                 "%u, клинок %u | за окно: выстрелов %u, попаданий "
                                 "%u (по монстрам %u), пуль в пропы %u, ударов %u | враждуют пар "
                                 "фракций %u (исходно %u) | с обидчиком %u, враг — "
                                 "обидчик %u, повернулись к обидчику %u\n",
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor, bc.bodies, bc.seeFoe, bc.fight,
                                 bc.gunLoaded, bc.gunEmpty, bc.blade,
                                 boiWindow.shots, boiWindow.hits,
                                 boiWindow.hitsMob, boiWindow.hitsProp,
                                 boiWindow.swings, feudPairs,
                                 feudPairsBase, bc.offended, bc.foeIsOffender,
                                 boiWindow.turned);
                    game::boi_channel_print(boiWindow, simTick, currentFloor);
                    boiWindow = game::BoiTally{};
                    game::place_window_print(hodWindow, simTick, currentFloor);
                    hodWindow = game::PlaceWindow{};
                }
                if (!reg.valid(player) || !reg.all_of<Controller>(player)) {
                    ++playerDeaths;
                    if (reg.valid(player)) reg.remove<CameraTag>(player);
                    player = entt::null;
                    giga::app::crash_log_breadcrumb("run", "player_death");
                    soak_log("[soak] EVENT run-over: тело камеры погибло на слое %u, "
                             "%s (это НЕ краш)\n",
                             static_cast<unsigned>(activeLayer),
                             shotPath ? "выход" : "экран RunOver");
                    if (shotPath) {
                        running = false;
                    } else {
                        nav.cancel();
                        if (liftRide != LiftRide::Idle) {
                            while (nav.baking()) {
                                nav.step(simTick);
                                SDL_Delay(2);
                            }
                            (void)nav.take_prebuilt();
                            streamer.prebuild_cancel();
                            liftRide = LiftRide::Idle;
                            liftSwapLayer = kInvalidLayer;
                            std::lock_guard<std::mutex> lk(g_restoreMx);
                            g_pendingRestore.clear();
                        }
                        samosborAutosaveWanted = false;
                        runStartAutosaveWanted = false;
                        DeathSummary ds{};
                        ds.cause = lastPlayerDeathCause;
                        ds.floor = currentFloor;
                        ds.deepestFloor = ledger.deepestFloor;
                        ds.deepestBand = ledger.deepestBand;
                        ds.accountRub = camera_account();
                        ds.kills = kills;
                        ds.playerDeaths = playerDeaths;
                        ds.containerTake = containerTake;
                        ds.survivedTicks = simTick;
                        ds.hasSavedRun = slot_occupied(g_saveSlot);
                        shell.enter_death_screen(ds);
                        showConsole = false;
                        attackHeld = false;
                        rmbHeld = false;
                        input.set_mouselook(false);
                        SDL_SetWindowRelativeMouseMode(window, false);
                        giga::app::crash_log_set_context(
                            currentFloor, simTick, g_saveSlot, "run_over");
                    }
                    break;
                }
                ++simTick;
                if (watch_light_phase_border(simTick - 1, simTick))
                    propPassNeedsRebuild = true;
                if (game::calendar_macro_border(simTick - 1, simTick)) {
                    macroStats = macroSim.step_world(pool, simTick, macroParams);
                    (void)game::chronicle_macro_ingest(chron, macroSim);
                    game::macro_probe_print(pool, macroSim);
                }
                simAccum -= kSimDt;
            }
            // Раз за кадр после всех тиков и до сборки тел рендером: решения тика позу не читают
            game::body_parts_step(reg, stack, activeLayer, simTick);
            if (guard >= 8 && simAccum >= kSimDt) {
                const unsigned long long dropped =
                    static_cast<unsigned long long>(simAccum / kSimDt);
                stuckDroppedTicks += dropped;
                simAccum = 0.0f;
                std::fprintf(stderr,
                             "[tick] кадр не уложился в бюджет: отброшено %llu "
                             "тиков (%.0f мс сим-долга), всего за прогон %llu\n",
                             dropped,
                             static_cast<double>(dropped) * kSimDt * 1000.0,
                             stuckDroppedTicks);
            }
            prof_add(kProfTick, profTickT0);
        }
        if (activeLayer != kInvalidLayer)
            game::equip_lamps_step(reg, pool, activeLayer,
                                   steer_frame_of(&stack.layer(activeLayer).gravity()),
                                   g_lampTable.hands);

        int fbw = 0, fbh = 0;
        SDL_GetWindowSizeInPixels(window, &fbw, &fbh);
        float aspect = fbh > 0 ? static_cast<float>(fbw) / fbh : 1.0f;
        const vec3 worldUp = (activeLayer != kInvalidLayer)
            ? stack.layer(activeLayer).gravity().up_vector()
            : vec3{0.0f, 0.0f, 1.0f};
        CameraMatrices camMat = compute_camera(reg, aspect, worldUp);
        if (camMat.valid)
            lastCamMat = camMat;
        else if (lastCamMat.valid)
            camMat = lastCamMat;
        const float eyeAspect =
            fbh > 0 ? (static_cast<float>(fbw) * 0.5f) / fbh : 1.0f;
        StereoCameraMatrices stereoCam =
            vrMode ? compute_stereo_camera(reg, eyeAspect, vrIpd, worldUp)
                   : StereoCameraMatrices{};
        // Если пара не собралась (нет камеры) — 3D нечем рисовать, кадр
        // остаётся моно, а не чёрным.
        const bool stereoFrame = vrMode && stereoCam.valid;
        renderer.stereo3d = stereoFrame;

        hud.begin_frame();
        char interactBuf[96];
        if (shell.screen == AppScreen::Playing) {
            HudContext hctx;
            hctx.reg = &reg;
            hctx.pool = &pool;
            hctx.player = player;
            hctx.samosbor = &samosbor;
            hctx.needsTick = &needs;
            hctx.stereo3d = stereoFrame;
            hctx.hideCrosshair = showBloknet || showConsole || shell.window != UiWindow::None || !shell.playing();
            hctx.tick = simTick;
            if (shell.playing() && reg.valid(player) &&
                activeLayer != kInvalidLayer) {
                if (const char* what = game::focus_prompt(
                        g_focus, stack.layer(activeLayer), doors, &reg)) {
                    const game::ItemId need =
                        g_focus.what == game::Focus::What::Entity
                            ? game::need_item_of(reg, g_focus.entity)
                            : game::kInvalidItem;
                    if (need != game::kInvalidItem)
                        std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s № %u",
                                      bind_key("interact"), what,
                                      static_cast<unsigned>(game::item_inst(need)));
                    else
                        std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s",
                                      bind_key("interact"), what);
                    hctx.interactPrompt = interactBuf;
                } else if (const game::NetworkField* nf = nav.network();
                           nf != nullptr && nf->built()) {
                    const std::uint16_t swId = game::network_find_switch_near(
                        *nf, reg.get<Transform>(player).pos, 2.5f,
                        game::NetworkDomain::Power);
                    if (swId != game::kNoNetworkNode && swId < nf->nodes.size()) {
                        std::snprintf(
                            interactBuf, sizeof interactBuf, "[%s]  %s",
                            bind_key("interact"),
                            nf->nodes[swId].enabled != 0u
                                ? "Щиток: обесточить линию"
                                : "Щиток: подать питание");
                        hctx.interactPrompt = interactBuf;
                    }
                }
            }
            // Слово после деяния (отказ или обрыв) — две секунды сим-времени.
            if (deedNote[0] != '\0' &&
                simTick - deedNoteAt < static_cast<std::uint64_t>(2 * kSimHz))
                hctx.deedNote = deedNote;
            if (rumourLine[0] != '\0') hctx.rumourLine = rumourLine;
            if (speechLine != nullptr && speechLine[0] != '\0') {
                hctx.speechLine = speechLine;
                hctx.speechSit = game::speech_situation_name(speechSit);
            }
            if (reg.valid(player) && activeLayer != kInvalidLayer) {
                const vec3& gp = reg.get<Transform>(player).pos;
                const std::uint32_t lvl = medium_level_at(
                    stack.layer(activeLayer),
                    macro_index(wrap_macro(static_cast<int>(
                                    std::floor(gp.x / kCellSize))),
                                wrap_macro(static_cast<int>(
                                    std::floor(gp.y / kCellSize))),
                                wrap_macro(static_cast<int>(
                                    std::floor(gp.z / kCellSize)))));
                hctx.gas.water = static_cast<std::uint16_t>(lvl & 0xFFFFu);
                hctx.gas.gas = static_cast<std::uint16_t>(lvl >> 16);
                hctx.gas.valid = true;
            }
            if (!showBloknet) hud_ui_draw(hctx);
        }
        if (showHud && (shell.screen == AppScreen::Playing ||
                        shell.screen == AppScreen::Pause))
        {
            ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
            ImGui::Begin("gigahrush2");
            ImGui::Text("%.1f FPS (%.2f ms) @ %dx%d (%.1f Mpx)",
                        frameDt > 0 ? 1.0f / frameDt : 0.0f, frameDt * 1000.0f,
                        fbw, fbh, static_cast<float>(fbw) * fbh * 1e-6f);
#ifndef NDEBUG
            // A slow frame must never be mistaken for a code regression when it
            // is really an unoptimized tree (see the [build] line at launch).
            ImGui::TextColored(crt::kAmber, "%s", kBuildKind);
#endif
            ImGui::Text("cpu record: cube %.2f ms | body %.2f ms", cubeMs, bodyMs);
            ImGui::Text("mirror: dirty %u | up %u cells %.1f KiB | pages %u%s",
                        voxelMirror.dirty_backlog(),
                        voxelMirror.last_flush_cells(),
                        static_cast<double>(voxelMirror.last_flush_bytes()) /
                            1024.0,
                        voxelMirror.pages_in_pool(),
                        voxelMirror.page_overflowed() ? " OVERFLOW" : "");
            if (renderer.timer.supported()) {
                ImGui::Text("gpu: world %.3f | bodies %.3f | props %.3f | "
                            "sim %.3f | hud %.3f | frame %.3f ms",
                            renderer.timer.pass_ms(gpu::GpuPass::World),
                            renderer.timer.pass_ms(gpu::GpuPass::Bodies),
                            renderer.timer.pass_ms(gpu::GpuPass::Props),
                            renderer.timer.pass_ms(gpu::GpuPass::SimPhysics),
                            renderer.timer.pass_ms(gpu::GpuPass::Hud),
                            renderer.timer.frame_ms());
                ImGui::Text("gpu peak: world %.3f | bodies %.3f | props %.3f | "
                            "sim %.3f | hud %.3f | frame %.3f ms | drop %u",
                            renderer.timer.pass_ms_max(gpu::GpuPass::World),
                            renderer.timer.pass_ms_max(gpu::GpuPass::Bodies),
                            renderer.timer.pass_ms_max(gpu::GpuPass::Props),
                            renderer.timer.pass_ms_max(gpu::GpuPass::SimPhysics),
                            renderer.timer.pass_ms_max(gpu::GpuPass::Hud),
                            renderer.timer.frame_ms_max(), renderer.timer.dropped());
            } else {
                ImGui::TextUnformatted(
                    "gpu: n/a (no timestamps, or GIGA_GPU_TIMER=0)");
            }
            if (reg.valid(player)) {
                const auto& tr = reg.get<Transform>(player);
                const auto& ctl = reg.get<Controller>(player);
                const auto& ga = reg.get<GravityAffected>(player);
                ImGui::Text("pos  %.1f %.1f %.1f (layer %u)", tr.pos.x, tr.pos.y,
                            tr.pos.z, tr.layer);
                ImGui::Text("mode %s%s", ctl.fly ? "fly" : "walk",
                            ga.grounded ? " (grounded)" : "");
            } else {
                ImGui::TextUnformatted("pos  -- (no body: run over)");
                ImGui::TextUnformatted("mode --");
            }
            ImGui::Text("props %u | cull %s",
                        propPass.last_draw_count(),
                        cullPass.ready() ? "GPU-ready" : "off");
            {
                const game::AntourageBake* hudAb =
                    streamer.antourage_at_layer(registry, activeLayer);
                ImGui::Text("antourage: %zu instances | %zu wires (gpu %u) | "
                            "%zu cloths (gpu %u)",
                            hudAb ? hudAb->instances.size() : 0,
                            hudAb ? hudAb->wires.size() : 0,
                            verletPass.chain_count(),
                            hudAb ? hudAb->cloths.size() : 0,
                            verletPass.sheet_count());
                ImGui::Text("particles: %u alive / %u spawned | %zu drip emitters",
                            verletPass.particle_alive_count(),
                            verletPass.particle_spawned_total(),
                            dripEmitters.size());
            }
            std::int16_t php = 0, pmax = 0;
            if (game::entity_health(reg, pool, player, php, pmax))
                if (pmax > 0) {
                    const float frac = static_cast<float>(php) /
                                       static_cast<float>(pmax);
                    if (php <= 0)
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                            crt::kDanger);
                    else if (frac <= 0.25f)
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                            crt::kAmber);
                    else
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                            crt::kPhosphor);
                    ImGui::ProgressBar(frac, ImVec2(220.0f, 14.0f), "");
                    ImGui::PopStyleColor();
                    ImGui::SameLine();
                    ImGui::Text("HP %d / %d%s", php, pmax, php <= 0 ? "  DEAD" : "");
                }
            if (reg.valid(player)) {
                const float mv = game::body_quantity(reg, player, game::Quantity::Speed,
                                                     simTick);
                const float sp = game::body_quantity(reg, player, game::Quantity::Spread,
                                                     simTick);
                const bool rooted = locked_now<MoveLock>(reg, player, simTick);
                if (mv != 1.0f || sp != 1.0f || rooted)
                    ImGui::Text("эффекты: скорость x%.2f разброс x%.2f корень=%d",
                                static_cast<double>(mv), static_cast<double>(sp),
                                rooted ? 1 : 0);
            }
            if (reg.valid(player))
                if (const auto* pm = reg.try_get<game::PlayerMelee>(player))
                    kills = pm->kills;
            ImGui::Text("hits taken: %u | deaths: %u | kills: %u", meleeHits,
                        deaths, kills);
            // Character sheet. ASCII only, like every other printf/ImGui string in
            // this file — the Windows console is CP1251 and Cyrillic here mojibakes.
            if (reg.valid(player))
                if (const auto* rs = reg.try_get<game::RpgStats>(player)) {
                    const std::uint32_t need =
                        rs->level < game::kRpgLevelCap
                            ? game::xp_for_level(
                                  static_cast<std::uint8_t>(rs->level + 1))
                            : 0u;
                    if (need > 0)
                        ImGui::Text("LVL %u  XP %u / %u", rs->level, rs->xp, need);
                    else
                        ImGui::Text("LVL %u  (MAX)", rs->level);
                    char sheetRow[96];
                    int at = 0;
                    for (std::size_t a = 0; a < game::kAttrCount && at >= 0 &&
                                            at < static_cast<int>(sizeof(sheetRow));
                         ++a)
                        at += std::snprintf(sheetRow + at,
                                            sizeof(sheetRow) - static_cast<std::size_t>(at),
                                            "%s%s %u", a ? "  " : "", game::kAttrTag[a],
                                            rs->attr[a]);
                    ImGui::Text("%s%s", sheetRow,
                                rs->attrPoints > 0 ? "   [+pts: console attr]" : "");
                    ImGui::Text("PSI %u / %u", rs->psi, game::body_max_psi(reg, player, simTick));
                    ImGui::Text("PERKS %u%s", game::perks_taken(*rs),
                                game::perk_points(*rs) > 0 ? "   [+perk: console perk]" : "");
                }
            {
                std::int32_t carried = 0;
                int slots = 0;
                const game::NpcRef* nr = reg.valid(player)
                                             ? reg.try_get<game::NpcRef>(player)
                                             : nullptr;
                if (nr && pool.valid(nr->id)) {
                    const game::Inventory& inv = pool.inventory(nr->id);
                    carried = game::inventory_value(inv);
                    for (const auto& sl : inv.slots)
                        if (sl.item != game::kInvalidItem) ++slots;

                    // The player's HUD shows the player's DECISION, not a scan:
                    // fists until `equip` says otherwise. [equip.h]
                    const game::Equipped* peq =
                        reg.try_get<game::Equipped>(player);
                    const game::ItemId wpn = game::equipped_melee(inv, peq);
                    const game::ItemId arm = game::equipped_armour(inv, peq);
                    const game::MeleeDef* md = game::melee_for_item(wpn);
                    if (!md) md = &game::unarmed_melee();
                    if (const game::ItemId g_ = game::equipped_ranged(inv, peq);
                        g_ != game::kInvalidItem) {
                        const game::RangedDef* rd = game::ranged_for_item(g_);
                        const auto* prs = reg.try_get<game::PlayerRanged>(player);
                        if (rd)
                            ImGui::Text("gun: %s  %u x%u dmg  %u/%u mag  "
                                        "%u shots %u hits",
                                        game::item_name(g_), rd->dmg, rd->pellets,
                                        [&] {
                                            for (const game::ItemSlot& sl : inv.slots)
                                                if (sl.item == g_) return game::charge_of(sl);
                                            return std::uint16_t{0};
                                        }(),
                                        rd->magazine,
                                        prs ? prs->shots : 0, prs ? prs->hits : 0);
                    }
                    {
                        // rs above is scoped to the character-sheet if; re-fetch
                        // here so melee HUD shows RPG-scaled damage (RPGCMBT).
                        std::uint16_t shownDmg = md->dmg;
                        if (const auto* rsHud =
                                reg.try_get<game::RpgStats>(player)) {
                            const std::int16_t scaled = game::melee_damage(
                                *rsHud, wpn, static_cast<std::int16_t>(md->dmg),
                                game::body_e3(reg, player, game::Quantity::Melee, simTick));
                            shownDmg = static_cast<std::uint16_t>(
                                scaled > 1 ? scaled : std::int16_t{1});
                        }
                        ImGui::Text("weapon: %s (%u dmg) | armour: %s",
                                    wpn == game::kInvalidItem ? "fists"
                                                              : game::item_name(wpn),
                                    shownDmg,
                                arm == game::kInvalidItem ? "none"
                                                          : game::item_name(arm));
                    }
                }
                ImGui::Text("ACCOUNT %d rub | deepest %d (E%u)",
                            camera_account(),
                            ledger.deepestFloor, ledger.deepestBand);
                if (nr && pool.valid(nr->id)) {
                    const auto f = static_cast<game::Faction>(
                        pool.faction(nr->id) % game::kFactionCount);
                    if (game::mob_hostile_to(pool, nr->id))
                        ImGui::Text("body: %s  (hunted)", game::faction_name(f));
                    else
                        ImGui::TextColored(crt::kPhosphor,
                                           "body: %s  (monsters ignore you)",
                                           game::faction_name(f));
                }
                {
                    int shut = 0, open = 0;
                    for (auto ce : reg.view<const game::Container, const Transform>()) {
                        if (reg.get<const Transform>(ce).layer != activeLayer) continue;
                        if (reg.get<const game::Container>(ce).opened) ++open;
                        else ++shut;
                    }
                    ImGui::Text("crates %d unopened / %d emptied | took %d rub",
                                shut, open, containerTake);
                }
                if (saveLine[0] && simTick - saveLineAt < 6u * kSimHz)
                    ImGui::TextUnformatted(saveLine);
                ImGui::Text("loot %d rub (%d/%d slots) | band E%u",
                            carried, slots, game::kInvSlots,
                            game::economy_band(currentFloor));
                if (reg.valid(player)) {
                    if (const auto* nrW = reg.try_get<game::NpcRef>(player)) {
                        if (pool.valid(nrW->id)) {
                            const std::uint32_t heldG =
                                game::inventory_mass_g(pool.inventory(nrW->id));
                            const game::RpgStats rs =
                                reg.all_of<game::RpgStats>(player)
                                    ? reg.get<game::RpgStats>(player)
                                    : game::RpgStats{};
                            const std::uint32_t capG = game::carry_capacity_g(
                                game::body_quantity(reg, player, game::Quantity::Carry, simTick));
                            const game::EncumbranceEffect ee =
                                game::encumbrance_of(heldG, capG);
                            ImGui::Text(
                                "weight %.1f / %.0f kg (64 + 4 x STR %u) | "
                                "pace x%.2f | noise x%.2f%s",
                                static_cast<double>(heldG) / 1000.0,
                                static_cast<double>(capG) / 1000.0,
                                static_cast<unsigned>(
                                    rs.attr[static_cast<std::size_t>(game::Attr::Str)]),
                                static_cast<double>(ee.speedScale),
                                static_cast<double>(ee.noiseMult),
                                ee.overloaded ? "  OVERLOADED" : "");
                        }
                    }
                }
                std::uint32_t bankTotal = 0;
                for (std::size_t mi = 0; mi < game::kCraftMaterials; ++mi)
                    bankTotal += crafting.mat[mi];
                ImGui::Text("craft %u made / %u stripped / %u learned | %u units "
                            "banked",
                            crafted, scrapped, recipesLearned, bankTotal);
                ImGui::Text("society %u alive | +%u births / -%u deaths | %u in transit"
                            "%s",
                            macroStats.living, macroStats.births, macroStats.deaths,
                            macroStats.inTransit,
                            macroStats.birthsBlocked != 0
                                ? "  (RESERVE FLOOR: births refused)"
                                : "");
                ImGui::Text("day %.1f | macro tick %llu | "
                            "relations %u kills / %u shifts",
                            macroSim.day(),
                            static_cast<unsigned long long>(macroStats.tick),
                            relTick.kills, relTick.changes);
                {
                    game::RoomId prid = game::kNoRoom;
                    if (reg.valid(player)) {
                        const vec3 pp = reg.get<Transform>(player).pos;
                        prid = game::room_at(
                            floorRooms, static_cast<int>(pp.x / kCellSize),
                            static_cast<int>(pp.y / kCellSize),
                            static_cast<int>(pp.z / kCellSize));
                    }
                    const game::Fact* newest = nullptr;
                    const std::uint32_t near_ = game::chronicle_near(
                        chron, static_cast<std::int16_t>(currentFloor), prid,
                        simTick, &newest);
                    const std::uint32_t nearKill = game::chronicle_near_kind(
                        chron, static_cast<std::int16_t>(currentFloor), prid,
                        game::kVerbKill, simTick);
                    const std::uint32_t worldKill = game::chronicle_recent(
                        chron, game::kVerbKill, simTick);
                    char line[160] = {};
                    if (newest != nullptr)
                        game::fact_line(*newest, pool, simTick, line,
                                        sizeof(line));
                    ImGui::Text("летопись | %u фактов / %u забыто | здесь %u "
                                "(убийств %u) | в мире %u | %s",
                                chron.live(), chron.forgotten(), near_,
                                nearKill, worldKill,
                                newest != nullptr ? line : "мир пока ничего не помнит");
                    if (const auto* mref =
                            reg.valid(player) ? reg.try_get<game::NpcRef>(player) : nullptr) {
                        const game::Fact* mine = nullptr;
                        const std::uint32_t myN = game::chronicle_recent(
                            chron, game::kVerbCount, simTick, &mine,
                            game::npc_handle(mref->id, mref->gen));
                        char myLine[160] = "мир не помнит о тебе ничего";
                        if (mine != nullptr)
                            game::fact_line(*mine, pool, simTick, myLine, sizeof(myLine));
                        ImGui::Text("летопись о тебе | %u | %s", myN, myLine);
                    }
                }
                ImGui::Text("ai ON | %u seen / %u replan / %u switch | own ai %u / wander %u"
                            " | mem %u recall / %u filed / %u fled",
                            aiTick.considered,
                            aiTick.replanned, aiTick.switches, aiTick.aiOwned,
                            aiTick.wanderOwned, aiTick.recalled, aiTick.remembered,
                            aiTick.memoryFled);
                ImGui::Text("дело | %u seen / %u pick / %u walk / %u arrive"
                            " | %u unreach / %u offnav / %u idle | %u judged",
                            placeTick.considered, placeTick.picked,
                            placeTick.walking, placeTick.arrived,
                            placeTick.unreachable, placeTick.offnav,
                            placeTick.idle, placeTick.judged);
                {
                    std::uint8_t top[3] = {0, 0, 0};
                    std::uint32_t cnt[3] = {0, 0, 0};
                    for (std::uint8_t v = 0; v < game::kVerbCount; ++v) {
                        const std::uint32_t n = placeTick.byVerb[v];
                        if (n == 0) continue;
                        for (int s_ = 0; s_ < 3; ++s_)
                            if (n > cnt[s_]) {
                                for (int t = 2; t > s_; --t) {
                                    cnt[t] = cnt[t - 1];
                                    top[t] = top[t - 1];
                                }
                                cnt[s_] = n;
                                top[s_] = v;
                                break;
                            }
                    }
                    ImGui::Text("зачем | %s %u / %s %u / %s %u",
                                game::kVerbNames[top[0]], cnt[0],
                                game::kVerbNames[top[1]], cnt[1],
                                game::kVerbNames[top[2]], cnt[2]);
                }
            }
            // Nearest monster, by name. Doubles as the proof that the Cyrillic font
            // actually loaded: every one of the 69 names is Russian.
            {
                const char* threat = nullptr;
                float bestD2 = 1e30f;
                std::int16_t thp = 0, tmax = 0;
                if (reg.valid(player)) {
                    const vec3 me = reg.get<Transform>(player).pos;
                    for (auto me_ : reg.view<const game::MobRef, const Transform>()) {
                        const Transform& t = reg.get<const Transform>(me_);
                        if (t.layer != activeLayer) continue;
                        const float dx = wrap_delta_f(me.x, t.pos.x, kWorldExtent);
                        const float dy = wrap_delta_f(me.y, t.pos.y, kWorldExtent);
                        const float dz = wrap_delta_f(me.z, t.pos.z, kWorldExtent);
                        const float d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 >= bestD2) continue;
                        bestD2 = d2;
                        const game::MobRef& m = reg.get<const game::MobRef>(me_);
                        threat = game::mob_name(static_cast<game::MobKind>(m.kind));
                        thp = m.hp;
                        tmax = m.maxHp;
                    }
                }
                if (threat)
                    ImGui::Text("nearest: %s  %d/%d hp  %.1f m", threat, thp, tmax,
                                std::sqrt(bestD2));
                else
                    ImGui::TextUnformatted("nearest: -");
            }
            {
                game::SoundEval hudEar{};
                const game::Noise* ln =
                    reg.valid(player) && stack.valid(activeLayer)
                        ? game::sound_loudest_heard(
                              &nav.sound_field(), stack.layer(activeLayer).grid(),
                              stack.layer(activeLayer).subfields().find<CellType>(
                                  kSubMaterialName),
                              noiseField, activeLayer, reg.get<Transform>(player).pos,
                              1.0f, game::kNoiseAnonActor, &hudEar)
                        : nullptr;
                if (ln)
                    ImGui::TextColored(crt::kAmber,
                                       "NOISE %s %.0f dB  %.1f m, here %.0f dB  %.2f s left"
                                       "  | %u live, %u investigating",
                                       game::noise_source_name(
                                           static_cast<game::NoiseSource>(ln->source)),
                                       ln->levelDb, hudEar.pathM, hudEar.heardDb,
                                       ln->ttlMs * 0.001f,
                                       static_cast<unsigned>(noiseField.live()),
                                       heardMobs);
                else
                    ImGui::Text("noise: - (%u live, %u dropped)",
                                static_cast<unsigned>(noiseField.live()),
                                noiseField.dropped);
            }
            {
                const auto ph = static_cast<game::SamosborPhase>(samosbor.phase);
                const float fogScale = samosbor_fog_scale(samosbor);
                const bool danger =
                    ph == game::SamosborPhase::Warning ||
                    ph == game::SamosborPhase::Active;
                if (danger)
                    ImGui::TextColored(crt::kDanger,
                                       "SAMOSBOR %s  %s  %.0f%%  (%.1f s left)",
                                       game::samosbor_phase_name(ph),
                                       game::samosbor_variant_name(
                                           static_cast<game::SamosborVariant>(
                                               samosbor.variant)),
                                       game::samosbor_phase01(samosbor) * 100.0f,
                                       samosbor.phaseMs * 0.001f);
                else
                    ImGui::Text("samosbor %s  (%.0f s %s)",
                                game::samosbor_phase_name(ph),
                                samosbor.phaseMs * 0.001f,
                                ph == game::SamosborPhase::Idle ? "to warning"
                                                                : "left");
                ImGui::Text("duty here %.1f%% | cycles %u | fog x%.2f | took %d hp",
                            game::samosbor_duty01(currentFloor) * 100.0f,
                            samosborCycles, fogScale, samosborDamage);
                if (elevDiagLine[0] && simTick - elevDiagAt < 8u * kSimHz)
                    ImGui::TextColored(crt::kPhosphor, "%s", elevDiagLine);
                if (reg.valid(player) && activeLayer != kInvalidLayer) {
                    const vec3& gp = reg.get<Transform>(player).pos;
                    const std::uint32_t lvl = medium_level_at(
                        stack.layer(activeLayer),
                        macro_index(wrap_macro(static_cast<int>(
                                        std::floor(gp.x / kCellSize))),
                                    wrap_macro(static_cast<int>(
                                        std::floor(gp.y / kCellSize))),
                                    wrap_macro(static_cast<int>(
                                        std::floor(gp.z / kCellSize)))));
                    ImGui::Text("medium: water %u gas %u (кванты клетки)",
                                lvl & 0xFFFFu, lvl >> 16);
                }
            }
            {
                const game::Needs& nd = [&]() -> const game::Needs& {
                    static game::Needs blank{};
                    if (reg.valid(player))
                        if (const auto* nr_ = reg.try_get<game::NpcRef>(player))
                            if (pool.valid(nr_->id)) return pool.needs(nr_->id);
                    return blank;
                }();
                // Minutes, not percent: the decision this clock exists to force is
                // "do I have time for one more floor", and that is asked in minutes.
                const float toDmg = needs.secondsToDamage;
                const bool warn = needs.warned != 0 || needs.failed != 0;
                if (warn)
                    ImGui::TextColored(crt::kDanger,
                                       "NEEDS food %.0f water %.0f sleep %.0f"
                                       "  | %.1f min to damage%s",
                                       nd.food, nd.water, nd.sleep, toDmg / 60.0f,
                                       needs.failed ? "  BLEEDING" : "");
                else
                    ImGui::Text("needs food %.0f water %.0f sleep %.0f"
                                "  | %.1f min to damage",
                                nd.food, nd.water, nd.sleep, toDmg / 60.0f);
                ImGui::Text("pressure pee %.0f poo %.0f | speed x%.2f | starved %d hp",
                            nd.pee, nd.poo, needs.speedScale, needsHpLost);
            }
            if (rumourLine[0])
                ImGui::TextColored(crt::kPhosphor, "\"%s\"",
                                   rumourLine);
            if (speechLine != nullptr)
                ImGui::TextColored(crt::kAmber, "[%s] %s",
                                   game::speech_situation_name(speechSit), speechLine);
            ImGui::Text("nav: %s  (last zone bake %.0f ms, async)",
                        nav.baking() ? "BAKING - crowd idle"
                                     : (nav.ready() ? "ready" : "none"),
                        nav.last_zones_ms());
            ImGui::Text("mobs: %u live on this floor",
                        game::count_layer_mobs(reg, activeLayer));
            ImGui::Text("body parts: %u, %u past the cull  (pop %u alive / %u ever / %u slots)",
                        propPass.dynamic_count(),
                        propPass.culled_count(gpu::MeshSet::Dynamic),
                        pool.alive(), pool.count(),
                        pool.capacity());
            ImGui::Text("floor %d: %s (target pop %u)", currentFloor,
                        currentSpec ? currentSpec->name : "?",
                        currentSpec ? currentSpec->population : 64u);
            {
                if (macroSim.tick() == 0)
                    ImGui::Text("society: warming up (first macro tick at %.1f s)",
                                static_cast<float>(game::kMacroPeriodTicks) *
                                    kSimDt);
                else
                    ImGui::Text("society: %u living  +%u/-%u  %u in transit  "
                                "| reserve %u  (t%llu, day %.1f)",
                                macroStats.living, macroStats.births,
                                macroStats.deaths, macroStats.inTransit,
                                macroStats.reserveRemaining,
                                static_cast<unsigned long long>(macroStats.tick),
                                macroSim.day());
            }
            ImGui::TextUnformatted(
                "WASD ход | мышь обзор | Tab курсор | Space прыжок | F дело/взять/дверь | P нужда | I сумка | L лифт | ЛКМ/ПКМ руки | ~ консоль (fly/heal/grenade/ft) | F5/F9 | Esc");
            ImGui::End();
        }

        auto make_bloknet_snap = [&]() -> BloknetLiveSnap {
            BloknetLiveSnap sn{};
            sn.floor = currentFloor;
            sn.simTick = simTick;
            const auto ph = static_cast<game::SamosborPhase>(samosbor.phase);
            sn.samosborWarning = (ph == game::SamosborPhase::Warning);
            sn.samosborActive = (ph == game::SamosborPhase::Active);
            sn.samosborAftermath = (ph == game::SamosborPhase::Aftermath);
            sn.samosborCount = samosbor.count;
            const game::SamosborAlarm al = game::samosbor_alarm(samosbor);
            if (al.on && al.text[0] != '\0') sn.samosborAlarmText = al.text;
            if (const game::NetworkField* nf = nav.network(); nf != nullptr && nf->built()) {
                for (std::uint16_t i = 0; i < nf->outageCount; ++i) {
                    if (nf->outages[i].domain == static_cast<std::uint8_t>(game::NetworkDomain::Power))
                        ++sn.powerOutages;
                }
                for (std::uint16_t i = 0; i < nf->breachCount; ++i) {
                    if (nf->breaches[i].domain == static_cast<std::uint8_t>(game::NetworkDomain::Water))
                        ++sn.waterBreaches;
                }
            }
            const std::uint32_t live = chron.live();
            const std::uint32_t take = live < BloknetLiveSnap::kMaxChronicleLines
                                           ? live
                                           : static_cast<std::uint32_t>(BloknetLiveSnap::kMaxChronicleLines);
            for (std::uint32_t i = 0; i < take; ++i) {
                if (const game::Fact* f = chron.nth(live - 1u - i)) {
                    char line[192] = {};
                    if (game::fact_line(*f, pool, simTick, line, sizeof line) > 0) {
                        sn.chronicleLines[sn.chronicleCount++] = line;
                    }
                }
            }
            return sn;
        };

        if (showConsole) {
            const bool wasOpen = showConsole;
            refresh_console_ctx();
            draw_console_ui(&showConsole, &consoleFocus, consoleInput,
                            sizeof consoleInput, console, consoleCtx, consoleLog,
                            consoleHistory, consoleHistPos);
            if (wasOpen && !showConsole && shell.playing() &&
                shell.window == UiWindow::None && !showBloknet)
                sync_mouse_capture(true);
        }

        if (s_bloknetToggle) {
            s_bloknetToggle = false;
            showBloknet = !showBloknet;
            if (showBloknet) {
                showConsole = false;
                sync_mouse_capture(false);
            } else if (shell.playing() && shell.window == UiWindow::None) {
                sync_mouse_capture(true);
            }
        }
        if (showBloknet) {
            const bool wasOpen = showBloknet;
            const BloknetLiveSnap bsnap = make_bloknet_snap();
            draw_bloknet_ui(&showBloknet, bloknetUi, bsnap);
            if (wasOpen && !showBloknet && shell.playing() &&
                shell.window == UiWindow::None && !showConsole)
                sync_mouse_capture(true);
        }

        if (shell.window != UiWindow::Inventory || !reg.valid(lootEntity)) {
            lootEntity = entt::null;
            lootIsBarter = false;
        }
        // Партнёр сделки обязан оставаться жив: труп торговца — уже труп,
        // его обыскивают, а не торгуются ([conversation.md]).
        if (lootIsBarter && (!pool.valid(convNpc) || !pool.alive(convNpc))) {
            lootEntity = entt::null;
            lootIsBarter = false;
        }
        if ((shell.window == UiWindow::Inventory) && reg.valid(player)) {
            if (const auto* nrInv = reg.try_get<game::NpcRef>(player);
                nrInv && pool.valid(nrInv->id)) {
                game::Inventory& pinv = pool.inventory(nrInv->id);
                game::Equipped& peq =
                    reg.get_or_emplace<game::Equipped>(player);
                InvUiPolicy policy{};  // self-режим: см. [inventory.md]
                policy.instances = &g_itemInstances;
                policy.allowUse = true;

                game::Container* boxC = nullptr;
                game::Corpse* corpseC = nullptr;
                game::Inventory* npcInv = nullptr;
                InvUiSide side{};
                game::BarterPreview bpv{};
                std::uint16_t ownQty[game::kInvSlots]{};
                std::uint16_t otherQty[game::kInvSlots]{};
                std::uint16_t ownCap[game::kInvSlots]{};
                std::uint16_t otherCap[game::kInvSlots]{};
                game::BarterTerms bterms{};
                std::int64_t barterCredit = 0;
                game::NpcHandle barterMe = game::kInvalidHandle;
                const game::Equipped* npcEq = nullptr;
                if (lootEntity != entt::null && lootIsBarter) {
                    // Сделка ([conversation.md]): вторая сетка — ПУЛ-СТРОКА
                    // собеседника (его настоящая сумка), политика — deal.
                    npcInv = &pool.inventory(convNpc);
                    npcEq = reg.try_get<game::Equipped>(lootEntity);
                    side.title = "БАРТЕР";
                    side.slots = npcInv->slots;
                    side.count = game::kInvSlots;
                    bterms = game::barter_terms_for(
                        static_cast<game::Faction>(pool.faction(convNpc)));
                    if (const auto* nrb = reg.try_get<game::NpcRef>(player);
                        nrb != nullptr && game::npc_ref_current(pool, *nrb))
                        barterMe = game::npc_handle(nrb->id, nrb->gen);
                    barterCredit = game::desire_debt(g_desires, pool.handle(convNpc), barterMe);
                    bpv = game::barter_preview(pinv, &peq, *npcInv, npcEq, barterOffer,
                                               bterms, barterCredit);
                    for (int i = 0; i < game::kInvSlots; ++i) {
                        ownQty[i] = game::barter_offered(barterOffer, game::BarterSide::Own,
                                                         pinv, &peq, i);
                        otherQty[i] = game::barter_offered(barterOffer, game::BarterSide::Their,
                                                           *npcInv, npcEq, i);
                        ownCap[i] = game::barter_cap(pinv, &peq, i);
                        otherCap[i] = game::barter_cap(*npcInv, npcEq, i);
                    }
                    if (!bpv.anyMarked && barterCredit > 0) {
                        std::snprintf(dealLine, sizeof dealLine,
                                      "должен тебе %lld руб — отметь, что берёшь в счёт долга",
                                      static_cast<long long>(barterCredit));
                    } else if (!bpv.anyMarked) {
                        std::snprintf(dealLine, sizeof dealLine,
                                      "отметь, что берёшь и что даёшь");
                    } else if (!bpv.covered) {
                        std::snprintf(
                            dealLine, sizeof dealLine,
                            "ВЗЯТЬ %lld | ДАТЬ %lld | не хватает %lld руб — добавь на весы",
                            static_cast<long long>(bpv.takeCost),
                            static_cast<long long>(bpv.givePay),
                            static_cast<long long>(bpv.cash));
                    } else if (bpv.creditUsed > 0) {
                        std::snprintf(
                            dealLine, sizeof dealLine,
                            "ВЗЯТЬ %lld | ДАТЬ %lld | в счёт долга %lld из %lld — "
                            "T подписать",
                            static_cast<long long>(bpv.takeCost),
                            static_cast<long long>(bpv.givePay),
                            static_cast<long long>(bpv.creditUsed),
                            static_cast<long long>(barterCredit));
                    } else if (bpv.cash < 0) {
                        std::snprintf(
                            dealLine, sizeof dealLine,
                            "ВЗЯТЬ %lld | ДАТЬ %lld | переплата %lld руб, сдачи нет — "
                            "T подписать",
                            static_cast<long long>(bpv.takeCost),
                            static_cast<long long>(bpv.givePay),
                            static_cast<long long>(-bpv.cash));
                    } else {
                        std::snprintf(
                            dealLine, sizeof dealLine,
                            "ВЗЯТЬ %lld | ДАТЬ %lld — T подписать",
                            static_cast<long long>(bpv.takeCost),
                            static_cast<long long>(bpv.givePay));
                    }
                    policy.deal = true;
                    policy.ownQty = ownQty;
                    policy.otherQty = otherQty;
                    policy.ownCap = ownCap;
                    policy.otherCap = otherCap;
                    policy.dealLine = dealLine;
                    policy.dealOk = bpv.ok;
                } else if (lootEntity != entt::null) {
                    if (lootIsCorpse) {
                        corpseC = reg.try_get<game::Corpse>(lootEntity);
                        boxC = reg.try_get<game::Container>(lootEntity);
                        if (boxC) {
                            side.title = "ТРУП";
                            side.slots = boxC->inv.slots;
                            side.count = game::kInvSlots;
                        }
                    } else {
                        boxC = reg.try_get<game::Container>(lootEntity);
                        if (boxC) {
                            side.title = game::container_def(
                                static_cast<game::ContainerKind>(boxC->kind)).title;
                            side.slots = boxC->inv.slots;
                            side.count = game::kInvSlots;
                        }
                    }
                }
                const bool twoSided = side.slots != nullptr;
                if (twoSided) policy.title = lootIsBarter ? "СДЕЛКА" : "ОБЫСК";

                auto take_box_slot = [&](int i, std::int32_t want) {
                    if (!boxC || want <= 0) return;
                    const game::ItemId it = boxC->inv.slots[i].item;
                    if (!game::item_valid(it)) return;
                    const std::uint16_t moved = game::container_take_slot(
                        reg, lootEntity, pinv, i,
                        static_cast<std::uint16_t>(want < kWholeStack ? want : kWholeStack),
                        &bus);
                    // Ценность руками считает carried (живой инвентарь).
                    containerTake += game::item_def(it).value * moved;
                };
                auto publish_rob_if_owned = [&](std::int32_t takenBefore) {
                    if (containerTake == takenBefore) return; // ничего не взято
                    if (!reg.valid(player)) return;
                    const vec3 pp = reg.get<Transform>(player).pos;
                    const game::RoomId rid = game::room_at(
                        floorRooms, static_cast<int>(pp.x / kCellSize),
                        static_cast<int>(pp.y / kCellSize),
                        static_cast<int>(pp.z / kCellSize));
                    const std::uint16_t roomOwner = floorRooms.room_owner(rid);
                    if (roomOwner == 0) return; // ничья
                    if (const auto* pref = reg.try_get<game::NpcRef>(player);
                        pref != nullptr && pool.valid(pref->id) &&
                        roomOwner <= game::kSocietyCount &&
                        pool.faction(pref->id) + 1u == roomOwner)
                        return;
                    game::deed_publish(bus, game::kVerbRob, player,
                                       game::kInvalidHandle, pp, simTick);
                };
                // Пустая цель помечается ПОСЛЕ мутаций: opened — память карты
                // «здесь уже был» ([container.h]), searched — её труп-близнец.
                auto mark_if_empty = [&]() {
                    if (boxC && boxC->inv.empty()) {
                        if (corpseC) corpseC->searched = true;
                        else boxC->opened = true;
                    }
                };

                InvUiRequest r = inventory_ui_draw(
                    invUi, policy, pinv, &peq,
                    game::inventory_mass_g(pinv),
                    game::carry_capacity_g(
                        game::body_quantity(reg, player, game::Quantity::Carry, simTick)),
                    twoSided ? &side : nullptr);
                if (lootIsBarter && npcInv && consoleCtx.dealVerb != game::DealVerb::None) {
                    const game::DealVerb dv = consoleCtx.dealVerb;
                    consoleCtx.dealVerb = game::DealVerb::None;
                    if (dv == game::DealVerb::Sign) {
                        r = {InvUiRequest::Kind::Commit};
                    } else {
                        const bool their = dv == game::DealVerb::Take;
                        const game::BarterSide sd =
                            their ? game::BarterSide::Their : game::BarterSide::Own;
                        const game::Inventory& from = their ? *npcInv : pinv;
                        const game::Equipped* fromEq = their ? npcEq : &peq;
                        std::int32_t left = consoleCtx.dealN;
                        for (int k = 0; k < game::kInvSlots && left != 0; ++k) {
                            const int i = left > 0 ? k : game::kInvSlots - 1 - k;
                            if (!game::item_valid(from.slots[i].item) ||
                                game::item_row(from.slots[i].item) !=
                                    game::item_row(consoleCtx.dealItem))
                                continue;
                            const std::int32_t was =
                                game::barter_offered(barterOffer, sd, from, fromEq, i);
                            left -= game::barter_offer_step(barterOffer, sd, from, fromEq, i,
                                                            left) -
                                    was;
                        }
                        std::fprintf(stderr, "[торг] t=%llu весы консолью: %s %s %+d, сдвинуто %+d\n",
                                     static_cast<unsigned long long>(simTick),
                                     their ? "его" : "своё",
                                     game::item_name(consoleCtx.dealItem), consoleCtx.dealN,
                                     consoleCtx.dealN - left);
                    }
                }
                switch (r.kind) {
                    case InvUiRequest::Kind::Offer: {
                        if (!lootIsBarter || !npcInv || r.slot >= game::kInvSlots) break;
                        const game::BarterSide sd =
                            r.other ? game::BarterSide::Their : game::BarterSide::Own;
                        const game::Inventory& from = r.other ? *npcInv : pinv;
                        const game::Equipped* fromEq = r.other ? npcEq : &peq;
                        const std::uint16_t n =
                            game::barter_offer_step(barterOffer, sd, from, fromEq, r.slot, r.n);
                        const std::uint16_t cap = game::barter_cap(from, fromEq, r.slot);
                        std::fprintf(stderr, "[торг] t=%llu весы: %s %s %u/%u%s\n",
                                     static_cast<unsigned long long>(simTick),
                                     r.other ? "его" : "своё",
                                     game::item_valid(from.slots[r.slot].item)
                                         ? game::item_name(from.slots[r.slot].item)
                                         : "пусто",
                                     n, cap,
                                     cap < from.slots[r.slot].count ? ", надетое не идёт" : "");
                        break;
                    }
                    case InvUiRequest::Kind::Commit: {
                        if (!lootIsBarter || !npcInv) break;
                        pendingBarter.offer = barterOffer;
                        pendingBarter.terms = bterms;
                        pendingBarter.credit = barterCredit;
                        pendingBarter.partner = lootEntity;
                        pendingBarter.theirId = convNpc;
                        pendingBarter.armed = true;
                        break;
                    }
                    case InvUiRequest::Kind::Take: {
                        const std::int32_t before = containerTake;
                        if (boxC && r.slot < game::kInvSlots)
                            take_box_slot(r.slot, r.n);
                        publish_rob_if_owned(before);
                        mark_if_empty();
                        game::sync_armour(reg, pool, player);
                        break;
                    }
                    case InvUiRequest::Kind::TakeAll: {
                        const std::int32_t before = containerTake;
                        for (int i = 0; i < game::kInvSlots; ++i)
                            take_box_slot(i, kWholeStack);
                        publish_rob_if_owned(before);
                        mark_if_empty();
                        game::sync_armour(reg, pool, player);
                        break;
                    }
                    case InvUiRequest::Kind::Give: {
                        game::ItemSlot& s = pinv.slots[r.slot];
                        if (!game::item_valid(s.item) || s.count == 0) break;
                        if (boxC && r.n > 0 &&
                            game::container_put(reg, lootEntity, s,
                                                static_cast<std::uint16_t>(
                                                    r.n < kWholeStack ? r.n : kWholeStack),
                                                &bus) > 0)
                            game::sync_armour(reg, pool, player);
                        break;
                    }
                    case InvUiRequest::Kind::Equip: {
                        bool handBusy = false;
                        if (game::hand_accepts(r.eqSlot)) {
                            const std::uint8_t h =
                                r.eqSlot == game::EquipSlot::Tool ? 1u : 0u;
                            for (auto ce : reg.view<CarriedBy>()) {
                                const auto& cb = reg.get<CarriedBy>(ce);
                                if (cb.carrier == player && cb.hand == h)
                                    handBusy = true;
                            }
                        }
                        if (!handBusy &&
                            (game::hand_accepts(r.eqSlot)
                                 ? game::equip_hand(
                                       pinv, peq, r.slot,
                                       r.eqSlot == game::EquipSlot::Tool)
                                 : game::equip_item(pinv, peq, r.slot)))
                            game::sync_armour(reg, pool, player);
                        break;
                    }
                    case InvUiRequest::Kind::Unequip:
                        game::unequip_slot(peq, r.eqSlot);
                        game::sync_armour(reg, pool, player);
                        break;
                    case InvUiRequest::Kind::Drop: {
                        game::ItemSlot& s = pinv.slots[r.slot];
                        if (s.item != game::kInvalidItem && s.count > 0) {
                            const vec3 at = reg.get<Transform>(player).pos;
                            game::spawn_pickup(reg, activeLayer, at, s.item, 1,
                                               s.charge);
                            if (--s.count == 0) s = game::ItemSlot{};
                            game::sync_armour(reg, pool, player);
                        }
                        break;
                    }
                    case InvUiRequest::Kind::Repair: {
                        pendingRepairSlot = r.slot;
                        pendingRepairStation = craft_station_under_aim();
                        break;
                    }
                    case InvUiRequest::Kind::Use:
                        if (r.slot < game::kInvSlots &&
                            pinv.slots[r.slot].item != game::kInvalidItem)
                            useItemWanted = pinv.slots[r.slot].item;
                        break;
                    default:
                        break;
                }
            }
        }

        if (consoleCtx.dealVerb != game::DealVerb::None) {
            consoleCtx.dealVerb = game::DealVerb::None;
            std::fprintf(stderr, "[торг] t=%llu deal: окно сделки не открыто — заявка снята\n",
                         static_cast<unsigned long long>(simTick));
        }
        if (consoleCtx.requestFloor != game::ConsoleContext::kNoRequest) {
            pendingTeleport = consoleCtx.requestFloor;
            pendingLandHub = consoleCtx.requestLandHub;
            consoleCtx.requestFloor = game::ConsoleContext::kNoRequest;
            consoleCtx.requestLandHub = -1;
        }

        if ((shell.window == UiWindow::Craft) && reg.valid(player)) {
            const game::InteractId bench = craft_station_under_aim();
            if (bench == game::interact_row("terminal")) {
                ImGui::SetNextWindowPos(ImVec2(14.0f, 14.0f), ImGuiCond_Always);
                ImGui::Begin("##term_mode", nullptr,
                             ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings);
                if (ImGui::Button(terminalTab == 0 ? "[ СБОРКА ]" : "  СБОРКА  "))
                    terminalTab = 0;
                ImGui::SameLine();
                if (ImGui::Button(terminalTab == 1 ? "[ ХРУЩНЕТ ]" : "  ХРУЩНЕТ  "))
                    terminalTab = 1;
                ImGui::End();
            } else {
                terminalTab = 0;
            }

            if (const auto* nrk = reg.try_get<game::NpcRef>(player)) {
                if (pool.valid(nrk->id)) {
                    bool craftOpen = true;
                    if (bench == game::interact_row("terminal") && terminalTab == 1) {
                        const BloknetLiveSnap bsnap = make_bloknet_snap();
                        draw_bloknet_ui(&craftOpen, bloknetUi, bsnap);
                    } else {
                        const game::Equipped* ceq = reg.try_get<game::Equipped>(player);
                        const CraftUiRequest crq = draw_crafting_window_ui(
                            &craftOpen, crafting, pool.inventory(nrk->id), ceq, bench);
                        if (crq.kind != CraftUiRequest::Kind::None &&
                            pendingCraftReq.kind == CraftUiRequest::Kind::None) {
                            pendingCraftReq = crq;
                        }
                    }
                    if (!craftOpen) {
                        shell.close_window();
                        if (shell.playing() && !showConsole && !showBloknet)
                            sync_mouse_capture(true);
                    }
                }
            }
        }

        if (shell.window == UiWindow::Journal && reg.valid(player)) {
            journalRows.clear();
            const auto* nrj = reg.try_get<game::NpcRef>(player);
            if (nrj != nullptr && game::npc_ref_current(pool, *nrj)) {
                const game::NpcHandle me = game::npc_handle(nrj->id, nrj->gen);
                for (const game::Desire& d : g_desires.rows) {
                    if (d.executor != me || (d.amount == 0 && d.debt == 0) ||
                        !pool.handle_valid(d.customer))
                        continue;
                    const game::NpcId cid = game::npc_handle_id(d.customer);
                    const game::ItemId want = game::item_of_row(d.target.id);
                    JournalRow r;
                    npc_title(pool, cid, r.who, sizeof r.who);
                    r.want = game::item_name(want);
                    r.floor = pool.floor(cid);
                    r.ageMin = static_cast<std::uint32_t>(
                        (simTick - d.since) / (static_cast<std::uint64_t>(kSimHz) * 60u));
                    r.have = game::inventory_count(pool.inventory(nrj->id), want);
                    r.amount = d.amount;
                    r.debt = d.debt;
                    journalRows.push_back(r);
                }
            }
            if (!journal_ui_draw(journalRows.data(), journalRows.size())) {
                shell.close_window();
                if (shell.playing() && !showConsole) sync_mouse_capture(true);
            }
        }

        if ((shell.window == UiWindow::Elevator) && reg.valid(player)) {
            const Transform& et = reg.get<Transform>(player);
            const int ecx = wrap_macro(static_cast<int>(et.pos.x / kCellSize));
            const int ecy = wrap_macro(static_cast<int>(et.pos.y / kCellSize));
            const int shaft = game::fast_hub_near(ecx, ecy);
            ImGui::SetNextWindowSize(ImVec2(360, 0), ImGuiCond_FirstUseEver);
            bool elevOpen = true;  // мост к bool* закрывашки окна
            if (ImGui::Begin("ЛИФТ", &elevOpen)) {
                if (shaft < 0) {
                    ImGui::TextColored(crt::kDanger,
                                       "[ВНЕ КАБИНЫ ЛИФТА]");
                    ImGui::TextWrapped(
                        "Встаньте в кабину лифта — 4 лифта на узлах 2x2 "
                        "(каждый второй узел решётки), одинаково на каждом "
                        "этаже.");
                } else {
                    ImGui::Text("ЛИФТ %d  |  ЭТАЖ %d", shaft, currentFloor);
                    const int cabin = game::fast_hub_at(ecx, ecy);
                    if (cabin < 0)
                        ImGui::TextColored(
                            crt::kAmber,
                            "[ПРОЁМ ЗАНЯТ] войдите в кабину — двери не "
                            "закроются");
                    if (cabin >= 0) fastTravel.unlock(currentFloor);
                    bool cabinPower = true;
                    if (cabin >= 0 && activeLayer != kInvalidLayer) {
                        const game::CabinCell curCabin = game::ride_from_cell(
                            reg, player, cabin, lift_cabin_coord(currentFloor, cabin),
                            steer_frame_of(&stack.layer(activeLayer).gravity()));
                        cabinPower = game::elevator_cabin_powered(
                            nav.network(), curCabin, simTick);
                        if (!cabinPower)
                            ImGui::TextColored(
                                crt::kDanger,
                                "Лифт обесточен — проверьте щиток");
                    }
                    ImGui::Separator();
                    refresh_console_ctx();
                    ImGui::BeginDisabled(cabin < 0 || !cabinPower);
                    if (ImGui::Button("ВНИЗ", ImVec2(-FLT_MIN, 0))) {
                        const int dst =
                            game::next_labelled_floor(registry, currentFloor, -1);
                        if (cabin >= 0 && dst != currentFloor) {
                            if (start_lift_ride(dst, cabin, /*deferFallback=*/true)) {
                                shell.close_window();
                                if (shell.playing() && !showConsole)
                                    sync_mouse_capture(true);
                            }
                        }
                    }
                    if (ImGui::Button("ВВЕРХ", ImVec2(-FLT_MIN, 0))) {
                        const int dst =
                            game::next_labelled_floor(registry, currentFloor, +1);
                        if (cabin >= 0 && dst != currentFloor) {
                            if (start_lift_ride(dst, cabin, /*deferFallback=*/true)) {
                                shell.close_window();
                                if (shell.playing() && !showConsole)
                                    sync_mouse_capture(true);
                            }
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::Separator();
                    ImGui::TextUnformatted("БЫСТРЫЙ ПЕРЕХОД");
                    int offered = 0;
                    for (int f = game::kMinFloor; f <= game::kMaxFloor; ++f) {
                        if (f == currentFloor) continue;
                        if (!fastTravel.unlocked(f)) continue;
                        if (registry.module_at(f) == game::kInvalidModule) continue;
                        char row[64];
                        std::snprintf(row, sizeof row, "ЭТАЖ %d##ft%d", f, f);
                        if (ImGui::Button(row, ImVec2(-FLT_MIN, 0))) {
                            int hub = -1;
                            if (game::fast_travel_gate(fastTravel, registry,
                                                       currentFloor, f, ecx,
                                                       ecy, &hub) ==
                                game::FastTravelGate::Ok) {
                                fastTravel.unlock(currentFloor);
                                if (start_lift_ride(f, hub, /*deferFallback=*/true)) {
                                    shell.close_window();
                                    if (shell.playing() && !showConsole)
                                        sync_mouse_capture(true);
                                }
                            }
                        }
                        ++offered;
                    }
                    if (offered == 0)
                        ImGui::TextDisabled("нет открытых этажей — доберитесь пешком");
                }
            }
            ImGui::End();
            if (!elevOpen) {
                shell.close_window();
                if (shell.playing() && !showConsole)
                    sync_mouse_capture(true);
            }
        }

        if (shell.window == UiWindow::Teller) {
            const auto* nrb = reg.valid(player) ? reg.try_get<game::NpcRef>(player)
                                                : nullptr;
            bool tellerValid = reg.valid(tellerEntity) && nrb != nullptr &&
                               pool.valid(nrb->id) &&
                               reg.all_of<Transform>(tellerEntity);
            if (tellerValid) {
                const vec3 pp = reg.get<Transform>(player).pos;
                const vec3 tp = reg.get<Transform>(tellerEntity).pos;
                const float dx = wrap_delta_f(pp.x, tp.x, kWorldExtent);
                const float dy = wrap_delta_f(pp.y, tp.y, kWorldExtent);
                const float dz = wrap_delta_f(pp.z, tp.z, kWorldExtent);
                const float reach = game::body_reach(pool.height_mm(nrb->id)) + 1.0f;
                tellerValid = dx * dx + dy * dy + dz * dz <= reach * reach;
            }
            if (!tellerValid) {
                tellerEntity = entt::null;
                shell.close_window();
                sync_mouse_capture(shell.playing() && !showConsole);
            } else {
                game::Inventory& binv = pool.inventory(nrb->id);
                std::int32_t& account = pool.account(nrb->id);
                const std::int64_t cash = game::inventory_money(binv);
                const auto* ia = reg.try_get<game::Interactable>(tellerEntity);
                const TellerUiRequest br = teller_ui_draw(
                    account, cash,
                    ia != nullptr ? game::interact_def(ia->row).prompt : "");
                if (br.depositAll || br.withdraw) pendingTeller = br;
                if (br.close) {
                    tellerEntity = entt::null;
                    shell.close_window();
                    sync_mouse_capture(shell.playing() && !showConsole);
                }
            }
        }

        if (shell.window == UiWindow::Conversation) {
            // Собеседник обязан быть жив, телесен и в досягаемости — каждый
            // кадр, не только при открытии: он может умереть или уйти.
            bool convValid = reg.valid(convEntity) && pool.valid(convNpc) &&
                             pool.alive(convNpc) && reg.valid(player);
            if (convValid) {
                const vec3 pp = reg.get<Transform>(player).pos;
                const vec3 np = reg.get<Transform>(convEntity).pos;
                const float dx = wrap_delta_f(pp.x, np.x, kWorldExtent);
                const float dy = wrap_delta_f(pp.y, np.y, kWorldExtent);
                const float dz = wrap_delta_f(pp.z, np.z, kWorldExtent);
                const auto* convNr = reg.try_get<game::NpcRef>(player);
                const float reach =
                    game::body_reach(convNr ? pool.height_mm(convNr->id) : 0) +
                    1.0f;
                convValid = dx * dx + dy * dy + dz * dz <= reach * reach;
            }
            if (!convValid) {
                shell.close_window();
                sync_mouse_capture(shell.playing() && !showConsole);
            } else {
                const game::ConvContext cctx = conv_ctx();
                game::ConvOption opts[game::kConvMaxOptions];
                const std::size_t nOpts =
                    game::conv_options(cctx, convState, opts, game::kConvMaxOptions);
                char header[128];
                npc_title(pool, convNpc, header, sizeof header);
                const ConvUiRequest cr = conversation_ui_draw(
                    convUi, header, convLine[0] ? convLine : nullptr, opts,
                    nOpts);
                if (cr.option >= 0) convAnswerWanted = cr.option;
                if (cr.wantClose) {
                    shell.close_window();
                    sync_mouse_capture(shell.playing() && !showConsole);
                }
            }
        }

        if (shell.screen == AppScreen::Intro) {
            ImGuiIO& io = ImGui::GetIO();
            ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
            ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
            ImGui::Begin("##intro", nullptr,
                         ImGuiWindowFlags_NoDecoration |
                             ImGuiWindowFlags_NoBackground |
                             ImGuiWindowFlags_NoInputs);
            ImDrawList* idl = ImGui::GetWindowDrawList();
            idl->AddRectFilled(ImVec2(0, 0), io.DisplaySize,
                               crt::kBackdropU32);
            // Пиксельная сборка «TENEVIK GAMES» ([intro_ui.h]) — палитра
            // красный/оранжевый/зелёный, у каждой клетки свой темп.
            const bool assembled = introFx.step_draw(
                idl, io.DisplaySize.x, io.DisplaySize.y, io.DeltaTime);
            const float cx = io.DisplaySize.x * 0.5f;
            if (assembled) {
                const char* sub = "экспериментальные независимые игры";
                const ImVec2 ss = ImGui::CalcTextSize(sub);
                idl->AddText(ImVec2(cx - ss.x * 0.5f, io.DisplaySize.y * 0.68f),
                             crt::kPhosphorDimU32, sub);
                static std::uint32_t introBlink = 0;
                if (((introBlink++) / 45u) % 2u == 0u) {
                    const char* hint = "[ нажмите любую клавишу ]";
                    const ImVec2 hs = ImGui::CalcTextSize(hint);
                    idl->AddText(
                        ImVec2(cx - hs.x * 0.5f, io.DisplaySize.y * 0.74f),
                        crt::kPhosphorHintU32, hint);
                }
            }
            ImGui::End();
        }
        if (shell.screen == AppScreen::Menu) {
            ImGuiIO& io = ImGui::GetIO();
            ImDrawList* mdl = ImGui::GetBackgroundDrawList();
            mdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize,
                               crt::kBackdropU32);
            introFx.step_draw(mdl, io.DisplaySize.x, io.DisplaySize.y,
                              io.DeltaTime);
            ImGui::SetNextWindowPos(
                ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::Begin("##mainmenu", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoSavedSettings);
            const ImVec2 btn(240.0f, 0.0f);
            if (shell.menuPage == 0) {
                // Титул теперь пиксельный, из клеток заставки ([intro_ui.h])
                // — ASCII-дубль в окне меню снят.
                ImGui::Separator();
                if (ImGui::Button("Новая игра", btn)) shell.menuPage = 2;
                if (ImGui::Button("Загрузить", btn)) shell.menuPage = 1;
                if (ImGui::Button("Управление", btn)) {
                    shell.menuPage = 3;
                    shell.settingsTab = "controls";
                }
                if (ImGui::Button("Настройки", btn)) {
                    shell.menuPage = 3;
                    shell.settingsTab = nullptr;
                }
                ImGui::Spacing();
                if (ImGui::Button("Выход", btn)) running = false;
            } else if (shell.menuPage == 1) {
                ImGui::TextUnformatted("Загрузить");
                ImGui::Separator();
                bool any = false;
                for (int s = 1; s <= kMaxSaveSlots; ++s) {
                    if (!slot_occupied(s)) continue;
                    any = true;
                    char label[32];
                    std::snprintf(label, sizeof label, "Слот %d", s);
                    if (ImGui::Button(label, btn)) {
                        // Входим в игру только после успешного read_run внутри
                        // perform_load_run() в начале кадра.
                        g_saveSlot = s;
                        loadWanted = true;
                    }
                }
                if (!any) ImGui::TextUnformatted("(сейвов пока нет)");
                if (saveLine[0])
                    ImGui::TextColored(crt::kDanger, "%s",
                                       saveLine);
                ImGui::Spacing();
                if (ImGui::Button("Назад", btn)) shell.menuPage = 0;
            } else if (shell.menuPage == 2) {
                ImGui::TextUnformatted("Новая игра — выбери слот");
                ImGui::Separator();
                for (int s = 1; s <= kMaxSaveSlots; ++s) {
                    char label[64];
                    std::snprintf(label, sizeof label, "Слот %d%s", s,
                                  slot_occupied(s) ? "  (перезапись)" : "");
                    if (ImGui::Button(label, btn)) {
                        g_saveSlot = s;
                        newRunWanted = true;
                        newRunWipeSlot = true;
                        newRunEnterPlaying = true;
                        newRunRetargetIntro = false;
                    }
                }
                ImGui::Spacing();
                if (ImGui::Button("Назад", btn)) shell.menuPage = 0;
            } else {
                ImGui::TextUnformatted("НАСТРОЙКИ");
                ImGui::Separator();
                // ТО ЖЕ окно вкладок, что в паузе ([settings_ui.h]) — один
                // код, два входа; заглушка «settings придут» снята.
                draw_settings_page();
                ImGui::Spacing();
                if (ImGui::Button("Назад", btn)) {
                    shell.menuPage = 0;
                    shell.settingsTab = nullptr;
                    rebindCapture = -1;
                }
            }
            ImGui::End();

            // U2.2: компактная CRT-памятка первых действий под главным меню.
            if (shell.menuPage == 0 && io.DisplaySize.y >= 580.0f) {
                ImGui::SetNextWindowPos(
                    ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - 20.0f),
                    ImGuiCond_Always, ImVec2(0.5f, 1.0f));
                ImGui::Begin("##menu_hints", nullptr,
                             ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoInputs);
                ImGui::TextColored(crt::kPhosphor,
                                   "ПАМЯТКА ОПЕРАТОРА // ПЕРВЫЕ ДЕЙСТВИЯ");
                ImGui::Separator();
                if (ImGui::BeginTable("##hint_rows", 2,
                                      ImGuiTableFlags_SizingFixedFit)) {
                    auto hint_row = [](const char* keys, const char* desc) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::TextColored(crt::kAmber, "%s", keys);
                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextUnformatted(desc);
                    };
                    char moveBuf[64], lookBuf[48], actBuf[48], invBuf[48],
                        conBuf[48], saveBuf[48];
                    std::snprintf(moveBuf, sizeof moveBuf, "[%s/%s/%s/%s] + [%s]",
                                  bind_key("move_fwd"), bind_key("move_left"),
                                  bind_key("move_back"), bind_key("move_right"),
                                  bind_key("jump"));
                    std::snprintf(lookBuf, sizeof lookBuf, "Мышь / [%s]",
                                  bind_key("mouselook"));
                    std::snprintf(actBuf, sizeof actBuf, "[%s]",
                                  bind_key("interact"));
                    std::snprintf(invBuf, sizeof invBuf, "[%s] / [%s]",
                                  bind_key("inventory"), bind_key("relief"));
                    std::snprintf(conBuf, sizeof conBuf, "[%s]",
                                  bind_key("console"));
                    std::snprintf(saveBuf, sizeof saveBuf, "[%s] / [%s] / [%s]",
                                  bind_key("save"), bind_key("load"),
                                  bind_key("menu"));
                    hint_row(moveBuf, "Движение и прыжок");
                    hint_row(lookBuf, "Обзор / переключение курсора");
                    hint_row(actBuf,
                             "Взаимодействие (двери, ящики, NPC, мебель, лифт)");
                    hint_row(invBuf, "Инвентарь / облегчение");
                    hint_row("Лифт 2x2",
                             "Зайдите в кабину и нажмите действие на панели "
                             "(или ft в консоли)");
                    hint_row(conBuf, "Служебная консоль (команды help, fly, ft)");
                    hint_row(saveBuf, "Сохранение / загрузка / пауза");
                    ImGui::EndTable();
                }
                ImGui::End();
            }
        }

        if (shell.screen == AppScreen::Pause) {
            ImGuiIO& io = ImGui::GetIO();
            ImGui::SetNextWindowPos(
                ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::Begin("Menu", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoSavedSettings);
            const ImVec2 btn(220.0f, 0.0f);
            if (shell.menuPage == 0) {
                ImGui::TextUnformatted("ПАУЗА");
                ImGui::Separator();
                struct MenuItem {
                    const char* label;
                    const char* command; // a console row — the menu adds nothing
                };
                static constexpr MenuItem kItems[] = {
                    {"Продолжить", "menu"},
                    {"Сохранить", "save"},
                    {"Загрузить", "load"},
                };
                refresh_console_ctx();
                for (const MenuItem& item : kItems)
                    if (ImGui::Button(item.label, btn)) exec_command(item.command);
                if (ImGui::Button("Управление", btn)) {
                    shell.menuPage = 3;
                    shell.settingsTab = "controls";
                }
                if (ImGui::Button("Настройки", btn)) {
                    shell.menuPage = 3;
                    shell.settingsTab = nullptr;
                }
                ImGui::Spacing();
                if (ImGui::Button("В главное меню", btn))
                    pauseMenuReturnWanted = true;
                if (ImGui::Button("Выйти", btn)) exec_command("quit");
            } else {
                ImGui::TextUnformatted("НАСТРОЙКИ");
                ImGui::Separator();
                draw_settings_page();
                ImGui::Spacing();
                if (ImGui::Button("Назад", btn)) {
                    shell.menuPage = 0;
                    shell.settingsTab = nullptr;
                    rebindCapture = -1;
                }
            }
            ImGui::End();
        }

        // U2.3: экран «РАН ОКОНЧЕН» со сводкой RunLedger и кнопками перезапуска.
        if (shell.screen == AppScreen::RunOver) {
            shell.death.hasSavedRun = slot_occupied(g_saveSlot);
            const DeathScreenAction da = draw_death_screen_ui(shell, saveLine);
            if (da == DeathScreenAction::ContinueFromSave) {
                loadWanted = true;
            } else if (da == DeathScreenAction::NewRun) {
                newRunWanted = true;
                newRunWipeSlot = true;
                newRunEnterPlaying = true;
                newRunRetargetIntro = false;
            } else if (da == DeathScreenAction::MainMenu) {
                newRunWanted = true;
                newRunWipeSlot = false;
                newRunEnterPlaying = false;
                newRunRetargetIntro = true;
            }
        }

        if (!doorDirty.empty()) {
            geometry_changed(game::GeomWriter::Door, activeLayer, doorDirty,
                             0xD00Du);
            if (activeLayer != kInvalidLayer)
                nav.sync_sound_doors(stack.layer(activeLayer), doors);
            doorDirty.clear();
        }
        if (!doorDirtyBuilt.empty()) {
            geometry_changed(game::GeomWriter::Door, doorDirtyBuiltLayer,
                             doorDirtyBuilt, 0xD00Du);
            if (doorDirtyBuiltLayer == activeLayer &&
                activeLayer != kInvalidLayer)
                nav.sync_sound_doors(stack.layer(activeLayer), doors);
            doorDirtyBuilt.clear();
        }

        if (g_regrowWatch >= 2 && activeLayer != kInvalidLayer)
            regrow_check(stack.layer(activeLayer), voxelMirror, "двери",
                         simTick);

        if (!antourageFalling.empty() && activeLayer != kInvalidLayer) {
            game::antourage_detach_step(stack.layer(activeLayer),
                                        antourageFalling, frameDt);
        }
        static std::vector<std::uint8_t> wireAliveFrame;
        static std::vector<std::uint8_t> wirePinsFrame;
        static std::vector<std::uint8_t> clothAliveFrame;
        static std::vector<std::uint32_t> clothPinsFrame;
        wireAliveFrame.clear();
        wirePinsFrame.clear();
        clothAliveFrame.clear();
        clothPinsFrame.clear();
        if (verletPass.ready() && activeLayer != kInvalidLayer &&
            (verletPass.chain_count() > 0 || verletPass.sheet_count() > 0)) {
            if (const game::AntourageBake* ab =
                    streamer.antourage_at_layer(registry, activeLayer)) {
                const World& wg = stack.layer(activeLayer);
                if (verletPass.chain_count() > 0) {
                    static game::FallClock wireFall;
                    static int wireFallFloor = INT_MIN;
                    static LayerId wireFallLayer = static_cast<LayerId>(~0u);
                    if (wireClockReset || wireFallFloor != currentFloor ||
                        wireFallLayer != activeLayer ||
                        wireFall.left.size() != ab->wires.size()) {
                        wireFall.clear();
                        wireFallFloor = currentFloor;
                        wireFallLayer = activeLayer;
                        wireClockReset = false;
                    }
                    for (std::size_t wi = 0; wi < ab->wires.size(); ++wi) {
                        const std::uint8_t m =
                            game::wire_live_pins(wg, ab->wires[wi]);
                        wirePinsFrame.push_back(m);
                        wireAliveFrame.push_back(
                            wireFall.step(wi, m != 0u, frameDt) ? 1u : 0u);
                    }
                }
                if (verletPass.sheet_count() > 0) {
                    // Cloth: same aliveness law, same clock.
                    static game::FallClock clothFall;
                    static int clothFallFloor = INT_MIN;
                    static LayerId clothFallLayer = static_cast<LayerId>(~0u);
                    if (clothClockReset || clothFallFloor != currentFloor ||
                        clothFallLayer != activeLayer ||
                        clothFall.left.size() != ab->cloths.size()) {
                        clothFall.clear();
                        clothFallFloor = currentFloor;
                        clothFallLayer = activeLayer;
                        clothClockReset = false;
                    }
                    for (std::size_t si = 0; si < ab->cloths.size(); ++si) {
                        const std::uint32_t m =
                            game::cloth_live_pins(wg, ab->cloths[si]);
                        clothPinsFrame.push_back(m);
                        clothAliveFrame.push_back(
                            clothFall.step(si, m != 0u, frameDt) ? 1u : 0u);
                    }
                }
            }
        }

        if (g_regrowWatch >= 2 && activeLayer != kInvalidLayer)
            regrow_check(stack.layer(activeLayer), voxelMirror,
                         "перед-рендером", simTick);
        g_frameMark.simMs = std::chrono::duration<float, std::milli>(
                                std::chrono::steady_clock::now() - g_frameT0)
                                .count();
        ++g_profSpans;  // см. объявление: сторож однокадровости разбора
        if (renderer.deviceLost) {
            giga::app::crash_log_write_fatal("VK_ERROR_DEVICE_LOST — устройство Vulkan потеряно");
            running = false;
        }
        if (renderer.begin_frame_cmd(window)) {
            VkCommandBuffer cmd = renderer.current_cmd();
            // по модулю цикла: часы едут в сейв, а float за часы игры теряет миллисекунды и мерцание грубеет
            float currentTimeSec =
                static_cast<float>(simTick & (kCycleTicks - 1)) * kSimDt;

            renderer.timer.pass_begin(cmd, gpu::GpuPass::LightGrid);
            if (lightGrid.ready() && !skip_pass("lightgrid")) {
                if (nav.take_light_swap() && nav.light_vis().valid()) {
                    const auto ctSw = std::chrono::steady_clock::now();
                    lightGrid.upload_baked_grid(
                        nav.light_vis().cells.data(),
                        nav.light_vis().cells.size(),
                        static_cast<std::uint32_t>(nav.light_gen()));
                    g_lightVisTableGen = nav.light_table_baked_tag();
                    light_log("[slots] full light bake landed at gen %u — dead "
                              "slots below it are now recyclable\n",
                              g_lightVisTableGen);
                    g_frameMark.lightSwapMs = carve_ms_since(ctSw);
                    std::fprintf(stderr,
                                 "[carve] light_swap upload %.2f ms (gen %llu)\n",
                                 static_cast<double>(g_frameMark.lightSwapMs),
                                 static_cast<unsigned long long>(nav.light_gen()));
                }
                {
                    const std::vector<std::uint32_t>* patchCells = nullptr;
                    if (nav.take_light_patch(&patchCells) &&
                        nav.light_vis().valid()) {
                        const auto ctPt = std::chrono::steady_clock::now();
                        lightGrid.upload_baked_cells(
                            nav.light_vis().cells.data(),
                            nav.light_vis().cells.size(), patchCells->data(),
                            patchCells->size(),
                            static_cast<std::uint32_t>(nav.light_gen()));
                        std::fprintf(
                            stderr,
                            "[carve] light_patch upload %zu cells %.2f ms "
                            "(gen %llu)\n",
                            patchCells->size(), carve_ms_since(ctPt),
                            static_cast<unsigned long long>(nav.light_gen()));
                    }
                }
                const auto ctLg = std::chrono::steady_clock::now();
                collect_scene_lights(lightGrid, camMat.eye, currentTimeSec, reg, activeLayer);
                {
                    static const bool kPresenceDbg =
                        std::getenv("GIGA_PRESENCE_DBG") != nullptr;
                    static std::uint32_t presenceDbgFrame = 0;
                    if (kPresenceDbg && (presenceDbgFrame++ % 120u) == 0u)
                        giga::presence_report();
                }
                lightGrid.update_and_dispatch(cmd);
                if (g_carveT.carved) g_carveT.lgridMs = carve_ms_since(ctLg);
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::LightGrid);




            {
                const bool fallingActive = !antourageFalling.empty();
                static bool fallingWasActive = false;
                if (propPassNeedsRebuild) {
                    const auto ctPs = std::chrono::steady_clock::now();
                    merge_ecs_prop_meshes(reg, activeLayer, propPass,
                                          streamer.antourage_at_layer(registry, activeLayer),
                                          stack.layer(activeLayer),
                                          &dripEmitters, &antourageFalling);
                    const float psMs = carve_ms_since(ctPs);
                    g_carveT.propSkinMs += psMs;
                    g_frameMark.propSkinMs += psMs;
                } else if (fallingActive || fallingWasActive) {
                    emit_prop_instances(propPass, &antourageFalling);
                }
                fallingWasActive = fallingActive;
            }
            const float cullFogEnd =
                kWorldExtent * kFogEndFrac * samosbor_fog_scale(samosbor);
            bodiesCollected = 0;
            if (!skip_pass("bodies"))
                bodiesCollected = gpu::collect_body_instances(
                    reg, activeLayer, camMat.eye, cullFogEnd, propPass);
            else
                propPass.clear_dynamic();
            static const bool noGpuCull = std::getenv("GIGA_NO_GPU_CULL") != nullptr;
            renderer.timer.pass_begin(cmd, gpu::GpuPass::Cull);
            if (!noGpuCull && cullPass.ready() && propPass.ready()) {
                propPass.set_use_gpu_culling(true);
                mat4 cullView = camMat.view;
                if (stereoFrame) {
                    const float back = gpu::stereo_cull_pullback(
                        vrIpd, stereoCam.left.proj.m[0]);
                    cullView = mat4_lookAt(camMat.eye - camMat.forward * back,
                                           camMat.eye - camMat.forward * back +
                                               camMat.forward,
                                           worldUp);
                }
                const mat4 vp = mat4_mul(camMat.proj, cullView);
                const uint32_t fIdx = renderer.currentFrame;
                const float torusPeriod = kWorldExtent;
                propPass.upload_instances(fIdx);
                for (int r = 0; r < gpu::kMeshRangeCount; ++r) {
                    uint32_t count = propPass.range_count(r);
                    if (count == 0) continue;
                    cullPass.record_cull(
                        cmd, vp, camMat.eye, cullFogEnd, torusPeriod,
                        propPass.instance_buffer(fIdx),
                        propPass.range_offset_bytes(r), count,
                        propPass.mesh(gpu::range_mesh(r)).lo,
                        propPass.mesh(gpu::range_mesh(r)).hi,
                        propPass.mesh(gpu::range_mesh(r)).indexCount, 0, 0, 0,
                        propPass.culled_instance_buffer(fIdx),
                        propPass.range_offset_bytes(r),
                        propPass.indirect_cmd_buffer(r, fIdx));
                }
            } else if (propPass.ready()) {
                propPass.set_use_gpu_culling(false);
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::Cull);

            {
                static std::vector<vec4> pushBodies;
                pushBodies.clear();
                for (auto e :
                     reg.view<const Transform, const AABB, const Renderable>()) {
                    if (reg.all_of<StaticPropTag>(e)) continue;
                    const Transform& tr = reg.get<const Transform>(e);
                    if (tr.layer != activeLayer) continue;
                    pushBodies.push_back(
                        vec4{tr.pos.x, tr.pos.y, tr.pos.z, 0.9f});
                    if (pushBodies.size() >= gpu::kMaxPushBodies) {
                        break;
                    }
                }
                verletPass.upload_bodies(
                    pushBodies.data(),
                    static_cast<std::uint32_t>(pushBodies.size()));
            }

            renderer.timer.pass_begin(cmd, gpu::GpuPass::SimPhysics);
            const float gpuSimDt = std::min(frameDt, 2.0f / 60.0f);
            if (verletPass.ready() && activeLayer != kInvalidLayer &&
                (verletPass.chain_count() > 0 || verletPass.sheet_count() > 0)) {
                // Живость и часы посчитаны ДО скобки (сим не зависит от
                // рендера) — здесь только запись в GPU-буферы.
                if (verletPass.chain_count() > 0 && !wirePinsFrame.empty()) {
                    const auto wireN =
                        static_cast<std::uint32_t>(wirePinsFrame.size());
                    verletPass.write_wire_alive(wireAliveFrame.data(), wireN);
                    verletPass.write_wire_pins(wirePinsFrame.data(), wireN);
                }
                if (verletPass.sheet_count() > 0 && !clothPinsFrame.empty()) {
                    const auto clothN =
                        static_cast<std::uint32_t>(clothPinsFrame.size());
                    verletPass.write_cloth_alive(clothAliveFrame.data(),
                                                 clothN);
                    verletPass.write_cloth_pins(clothPinsFrame.data(), clothN);
                }
            }

            if (!stainDirty.empty()) {
                geometry_changed(game::GeomWriter::Stain, activeLayer,
                                 stainDirty, 0u);
                stainDirty.clear();
            }
            if (!excretedCells.empty()) {
                std::sort(excretedCells.begin(), excretedCells.end());
                excretedCells.erase(
                    std::unique(excretedCells.begin(), excretedCells.end()),
                    excretedCells.end());
                geometry_changed(game::GeomWriter::Excretion, activeLayer,
                                 excretedCells, 0u);
                excretedCells.clear();
            }
            const bool mirrorCurrent =
                voxelMirror.holds(stack.layer(activeLayer));
            if (mirrorCurrent)
                mediumPass.drain_wakes(stack.layer(activeLayer), voxelMirror);
            renderer.timer.pass_begin(cmd, gpu::GpuPass::VoxelFlush);
            const auto ctVf = std::chrono::steady_clock::now();
            if (mirrorCurrent)
                voxelMirror.flush(cmd, renderer.currentFrame,
                                  stack.layer(activeLayer));
            g_carveT.flushMs = carve_ms_since(ctVf);
            renderer.timer.pass_end(cmd, gpu::GpuPass::VoxelFlush);

            renderer.timer.pass_begin(cmd, gpu::GpuPass::Medium);
            if (mediumPass.ready() && !mirrorCurrent) {
                // Материя за закрытыми створками стоит: подтики свопа не
                // копятся в долг и не догоняются рывком после него.
                mediumSubstepsDone = simTick / 4;
            } else if (mediumPass.ready()) {
                const std::uint64_t mediumTarget = simTick / 4;
                std::uint64_t owed = mediumTarget > mediumSubstepsDone
                                         ? mediumTarget - mediumSubstepsDone
                                         : 0;
                constexpr std::uint64_t kMediumMaxPerFrame = 8;
                if (owed > kMediumMaxPerFrame) {
                    std::fprintf(stderr,
                                 "[medium] dropping %llu substeps after a "
                                 "stall (cap %llu/frame)\n",
                                 static_cast<unsigned long long>(
                                     owed - kMediumMaxPerFrame),
                                 static_cast<unsigned long long>(
                                     kMediumMaxPerFrame));
                    mediumSubstepsDone = mediumTarget - kMediumMaxPerFrame;
                    owed = kMediumMaxPerFrame;
                }
                const CellStep md = regime_down(
                    stack.layer(activeLayer).gravity().regime);
                const auto ctMedR = std::chrono::steady_clock::now();
                mediumPass.record_substeps(
                    cmd, static_cast<std::uint32_t>(owed), md,
                    mediumSubstepsDone, stack.layer(activeLayer),
                    renderer.currentFrame, voxelMirror.flush_gen());
                g_mediumRecMs = carve_ms_since(ctMedR);
                mediumSubstepsDone += owed;
                static std::uint64_t mediumLastLog = 0;
                static const bool kMediumDbg =
                    std::getenv("GIGA_MEDIUM_DBG") != nullptr;
                if (kMediumDbg &&
                    (mediumPass.live_count() > 0 || mediumPass.overflowed()) &&
                    simTick - mediumLastLog >= 125) {
                    mediumLastLog = simTick;
                    std::fprintf(
                        stderr,
                        "[medium] live %u cells (active %u), %u quanta (%.0f l), woken %u, "
                        "slept %u, lazy %u, listTot %u, fade %u, skip %u, substeps %llu | шов: "
                        "ждал %u кадров, снимок до %u, стояло %llu | cpu ms: apply "
                        "%.2f rec %.2f%s\n",
                        mediumPass.live_count(), mediumPass.active_count(),
                        mediumPass.live_quanta(),
                        static_cast<double>(mediumPass.live_quanta()) * 15.6,
                        mediumPass.woken_total(), mediumPass.slept_total(),
                        mediumPass.lazy_total(), mediumPass.list_total(),
                        mediumPass.fade_total(), mediumPass.stale_skips(),
                        static_cast<unsigned long long>(mediumSubstepsDone),
                        mediumPass.seam_wait_frames(),
                        mediumPass.seam_snapshot_max(),
                        static_cast<unsigned long long>(
                            mediumPass.frozen_substeps_total()),
                        static_cast<double>(g_mediumApplyMs),
                        static_cast<double>(g_mediumRecMs),
                        mediumPass.overflowed() ? " [WAKE CARRY]" : "");
                }
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::Medium);

            if (g_carveT.carved) {
                const float compSum = g_carveT.sphereMs + g_carveT.lightMatMs +
                                      g_carveT.mirrorMarkMs + g_carveT.diffMs +
                                      g_carveT.patchMs +
                                      g_carveT.partMs + g_carveT.anchorMs +
                                      g_carveT.antrMs;
                g_frameMark.carveMs = g_carveT.siteMs + g_carveT.propSkinMs +
                                      g_carveT.lgridMs + g_carveT.flushMs;
                std::fprintf(
                    stderr,
                    "[carve] total %.2f ms (%zu cells): light_mat %.2f, "
                    "prop_skin %.2f, mirror_mark %.2f, "
                    "mirror_flush %.2f, lgrid %.2f, sphere %.2f, diff %.2f, "
                    "patch %.2f, anchor %.2f, antr %.2f, part %.2f, "
                    "unmeasured %.2f\n",
                    static_cast<double>(g_carveT.siteMs + g_carveT.propSkinMs +
                                        g_carveT.lgridMs + g_carveT.flushMs),
                    g_carveT.cells, static_cast<double>(g_carveT.lightMatMs),
                    static_cast<double>(g_carveT.propSkinMs),
                    static_cast<double>(g_carveT.mirrorMarkMs),
                    static_cast<double>(g_carveT.flushMs),
                    static_cast<double>(g_carveT.lgridMs),
                    static_cast<double>(g_carveT.sphereMs),
                    static_cast<double>(g_carveT.diffMs),
                    static_cast<double>(g_carveT.patchMs),
                    static_cast<double>(g_carveT.anchorMs),
                    static_cast<double>(g_carveT.antrMs),
                    static_cast<double>(g_carveT.partMs),
                    static_cast<double>(g_carveT.siteMs - compSum));
            }
            g_carveT = CarveTiming{};

            if (activeLayer != kInvalidLayer)
                verletPass.record_sim(
                    cmd, gpuSimDt,
                    stack.layer(activeLayer).gravity().global);
            renderer.timer.pass_end(cmd, gpu::GpuPass::SimPhysics);

            gpu::CubePush push{};
            push.viewProj = mat4_mul(camMat.proj, camMat.view);
            push.camPos = vec4{camMat.eye.x, camMat.eye.y, camMat.eye.z, 0.0f};
            const float fogScale = samosbor_fog_scale(samosbor);
            const float samosborPulse = std::clamp((1.0f - fogScale) / (1.0f - kSamosborFogSqueeze), 0.0f, 1.0f);
            push.fog = vec4{kWorldExtent * kFogStartFrac * fogScale * march_fog_mul(),
                            kWorldExtent * kFogEndFrac * fogScale * march_fog_mul(),
                            march_measure_mode(), 0.0f};
            push.torus = vec4{kWorldExtent, kAoDirect, samosborPulse, currentTimeSec};

            const std::uint32_t eyeCount =
                stereoFrame ? static_cast<std::uint32_t>(gpu::kStereoEyes) : 1u;
            const VkExtent2D frameExtent = renderer.swap().extent;
            gpu::ScreenRect eyeRect[gpu::kStereoEyes];
            gpu::CubePush eyePush[gpu::kStereoEyes];
            for (std::uint32_t e = 0; e < eyeCount; ++e) {
                eyeRect[e] = gpu::stereo_eye_rect(
                    static_cast<int>(frameExtent.width),
                    static_cast<int>(frameExtent.height), static_cast<int>(e),
                    static_cast<int>(eyeCount));
                eyePush[e] = push; // туман, торус, время — общие на кадр
                if (eyeCount > 1) {
                    const CameraMatrices& ec =
                        e == 0 ? stereoCam.left : stereoCam.right;
                    eyePush[e].viewProj = mat4_mul(ec.proj, ec.view);
                    eyePush[e].camPos = vec4{ec.eye.x, ec.eye.y, ec.eye.z, 0.0f};
                }
            }
            auto set_eye_viewport = [&](std::uint32_t e) {
                if (eyeCount == 1) return;
                const gpu::ScreenRect& r = eyeRect[e];
                VkViewport vp{};
                vp.x = static_cast<float>(r.x);
                vp.y = static_cast<float>(r.y);
                vp.width = static_cast<float>(r.w);
                vp.height = static_cast<float>(r.h);
                vp.minDepth = 0.0f;
                vp.maxDepth = 1.0f;
                vkCmdSetViewport(cmd, 0, 1, &vp);
                VkRect2D sc{};
                sc.offset = {r.x, r.y};
                sc.extent = {static_cast<std::uint32_t>(r.w),
                             static_cast<std::uint32_t>(r.h)};
                vkCmdSetScissor(cmd, 0, 1, &sc);
            };

            renderer.timer.pass_begin(cmd, gpu::GpuPass::Light);
            if (!skip_pass("world"))
                raymarchPass.record_light(cmd, renderer.currentFrame, eyePush,
                                          eyeRect, eyeCount,
                                          lightGrid.descriptor_set(),
                                          frameExtent);
            renderer.timer.pass_end(cmd, gpu::GpuPass::Light);

            renderer.timer.pass_begin(cmd, gpu::GpuPass::Raster);
            renderer.begin_pass(0.0f, 0.0f, 0.0f);
            std::uint64_t t0 = SDL_GetPerformanceCounter();
            renderer.timer.pass_begin(cmd, gpu::GpuPass::World);
            if (!skip_pass("world"))
                for (std::uint32_t e = 0; e < eyeCount; ++e) {
                    set_eye_viewport(e);
                    raymarchPass.record(cmd, renderer.currentFrame, eyePush[e],
                                        lightGrid.descriptor_set(), e);
                }
            renderer.timer.pass_end(cmd, gpu::GpuPass::World);
            std::uint64_t t1 = SDL_GetPerformanceCounter();
            // Draw the embodied population on the active layer (shared depth):
            // the mesh pass's dynamic set, in its own GPU-timer bracket.
            renderer.timer.pass_begin(cmd, gpu::GpuPass::Bodies);
            if (!skip_pass("bodies")) {
                for (std::uint32_t e = 0; e < eyeCount; ++e) {
                    set_eye_viewport(e);
                    propPass.record(cmd, renderer.currentFrame, eyePush[e],
                                    gpu::MeshSet::Dynamic,
                                    lightGrid.descriptor_set(),
                                    voxelMirror.shadow_set(),
                                    materialTex.body_atlas_set(),
                                    materialTex.textured()
                                        ? materialTex.texture_descriptor_set()
                                        : VK_NULL_HANDLE);
                }
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::Bodies);
            // Props: GPU-instanced arbitrary-mesh pass, same depth buffer.
            renderer.timer.pass_begin(cmd, gpu::GpuPass::Props);
            if (propPass.ready() && !skip_pass("props"))
                for (std::uint32_t e = 0; e < eyeCount; ++e) {
                    set_eye_viewport(e);
                    propPass.record(cmd, renderer.currentFrame, eyePush[e],
                                    gpu::MeshSet::Static,
                                    lightGrid.descriptor_set(),
                                    voxelMirror.shadow_set(),
                                    materialTex.body_atlas_set(),
                                    materialTex.textured()
                                        ? materialTex.texture_descriptor_set()
                                        : VK_NULL_HANDLE);
                }
            renderer.timer.pass_end(cmd, gpu::GpuPass::Props);


            renderer.timer.pass_begin(cmd, gpu::GpuPass::DrawPhysics);
            if (!skip_pass("physdraw")) {
            for (std::uint32_t e = 0; e < eyeCount; ++e) {
            set_eye_viewport(e);
            verletPass.record_draw_wires(cmd, eyePush[e], lightGrid.descriptor_set());
            verletPass.record_draw_cloths(cmd, eyePush[e], lightGrid.descriptor_set());
            // Particles LAST among world passes: alpha-blended sprites need
            // every opaque depth already written.
            verletPass.record_draw_shards(cmd, eyePush[e],
                                          lightGrid.descriptor_set());
            verletPass.record_draw_particles(cmd, eyePush[e],
                                             lightGrid.descriptor_set());
            }
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::DrawPhysics);


            std::uint64_t t2 = SDL_GetPerformanceCounter();
            cubeMs = static_cast<float>((t1 - t0) / freq * 1000.0);
            bodyMs = static_cast<float>((t2 - t1) / freq * 1000.0);

            renderer.begin_post_pass();
            renderer.timer.pass_end(cmd, gpu::GpuPass::Raster);
            renderer.timer.pass_begin(cmd, gpu::GpuPass::Hud);
            hud.render(cmd);
            renderer.timer.pass_end(cmd, gpu::GpuPass::Hud);
            {
                static vec3 lastAudioPos{0.0f, 0.0f, 0.0f};
                static float lastAudioYaw = 0.0f;
                static float lastAudioPitch = 0.0f;
                if (reg.valid(player)) {
                    lastAudioPos = reg.get<Transform>(player).pos;
                    if (const Controller* acam = reg.try_get<Controller>(player)) {
                        lastAudioYaw = acam->yaw;
                        lastAudioPitch = acam->pitch;
                    }
                }
                const bool worldAudioLive =
                    !shell.sim_frozen() && activeLayer != kInvalidLayer &&
                    reg.valid(player);
                if (!worldAudioLive) audioSys.stop_spatial();
                static const game::NoiseField kSilentNoise{};
                const World& aworld = stack.layer(
                    activeLayer != kInvalidLayer ? activeLayer : 0u);
                const MacroGrid& agrid = aworld.grid();
                const SubField<CellType>* asubMat =
                    worldAudioLive
                        ? aworld.subfields().find<CellType>(kSubMaterialName)
                        : nullptr;
                const GravityFrame agravity = steer_frame_of(&aworld.gravity());
                audioSys.update(
                    frameDt, lastAudioPos, lastAudioYaw, lastAudioPitch, agrid,
                    worldAudioLive ? noiseField : kSilentNoise,
                    activeLayer != kInvalidLayer ? activeLayer : LayerId{0},
                    worldAudioLive ? &nav.sound_field() : nullptr, asubMat,
                    &agravity);
            }
            renderer.end_frame(window);
            g_frameMark.renderMs =
                std::chrono::duration<float, std::milli>(
                    std::chrono::steady_clock::now() - g_frameT0)
                    .count() -
                g_frameMark.simMs;

            // --mirror-verify heartbeat: prove the incremental dirty path (not
            // just the wholesale uploads) against the CPU truth, ~every 5 s.
            if (mirrorVerify && (++mirrorFrame % 300u) == 0u &&
                !voxelMirror.entry_upload_pending()) {
                sync_seam(activeLayer, true);
                voxelMirror.verify(stack.layer(activeLayer));
                const MaskAuditStats ma =
                    audit_mask_law(stack.layer(activeLayer));
                std::fprintf(stderr,
                             "[canon] этаж %d: рыхлых атомов %zu, из них без "
                             "бита %zu (ОПЁРТЫХ %zu) | БИТОВ НАД НЕ-ТВЁРДЫМ "
                             "%zu в %zu клетках | неподвижной материи без "
                             "бита %zu\n",
                             currentFloor, ma.loose, ma.loose_unlaid,
                             ma.loose_unlaid_supported, ma.ghost_bits,
                             ma.ghost_cells,
                             ma.static_unmasked);
            }

            // Считаются только поданные кадры: пропуск свапчейна иначе тратил бы бюджет --shot до бейка нава
            if (shotPath) {
                ++shotFramesSeen;
                if (shotLiftWanted && shotLiftLeg < 2 &&
                    liftRide == LiftRide::Idle && nav.ready() &&
                    shotFramesSeen % 420 == 0 && reg.valid(player)) {
                    if (shotLiftLeg == 0) shotLiftHome = currentFloor;
                    const int src = currentFloor;
                    const int dst = (shotLiftLeg == 0) ? shotLift : shotLiftHome;
                    if (dst == src) {
                        ++shotLiftLeg;
                    } else {
                        auto& htr = reg.get<Transform>(player);
                        const int hcx = wrap_macro(
                            static_cast<int>(htr.pos.x / kCellSize));
                        const int hcy = wrap_macro(
                            static_cast<int>(htr.pos.y / kCellSize));
                        int hub = game::fast_hub_near(hcx, hcy);
                        if (hub < 0) hub = 0;
                        std::uint8_t ccx = 0, ccy = 0;
                        game::fast_hub_cell(hub, ccx, ccy);
                        htr.pos.x = (static_cast<float>(ccx) + 0.5f) * kCellSize;
                        htr.pos.y = (static_cast<float>(ccy) + 0.5f) * kCellSize;
                        start_lift_ride(dst, hub);
                        if (liftRide == LiftRide::Prebuilding) {
                            std::fprintf(stderr,
                                         "[lift-harness] нога %d: машина "
                                         "%d -> %d (hub %d, кадр %d)\n",
                                         shotLiftLeg, src, dst, hub,
                                         shotFramesSeen);
                        } else {
                            std::fprintf(stderr,
                                         "[lift-harness] нога %d: %d -> %d "
                                         "МАШИНА НЕ ПОЕХАЛА (prebuild отказал, "
                                         "синхронный фолбэк) — прогон браком\n",
                                         shotLiftLeg, src, dst);
                        }
                        ++shotLiftLeg;
                    }
                }
                if (shotRideDone < shotRide && shotFramesSeen % 420 == 0) {
                    game::NpcId pid = reg.valid(player)
                                          ? reg.get<game::NpcRef>(player).id
                                          : game::kInvalidNpc;
                    leave_current_floor(activeLayer);
                    game::RideResult r = streamer.travel(
                        stack, registry, reg, pool, player, currentFloor, -1,
                        game::kArrivalCoord, pid);
                    (void)arrive_after_ride(r, -1);
                    ++shotRideDone;
                }
                if (shotFramesSeen == shotFrames) {
                    gpu::capture_request(device, renderer, shotCap);
                } else if (shotFramesSeen > shotFrames) {
                    const bool ok =
                        gpu::capture_save(device, renderer, shotCap, shotPath);
                    std::fprintf(stderr, "shot: %s -> %s (floor %d, %d frames)\n",
                                 ok ? "saved" : "FAILED", shotPath, currentFloor,
                                 shotFramesSeen);
                    if (renderer.timer.supported()) {
                        // На тайлере (Apple) фрагменты исполняются на vkCmdEndRenderPass: скобки внутри пасса меряют пустоту
                        constexpr bool kTiler =
#ifdef __APPLE__
                            true;
#else
                            false;
#endif
                        for (std::uint32_t p = 0; p < gpu::kGpuPassCount; ++p) {
                            char mark[96] = "";
                            if constexpr (kTiler) {
                                if (gpu::kGpuPassRows[p].insideRenderPass)
                                    std::snprintf(
                                        mark, sizeof(mark),
                                        "  [in-pass: цена = дельта raster при "
                                        "GIGA_SKIP=%s]",
                                        gpu::kGpuPassRows[p].skipName);
                            }
                            std::fprintf(
                                stderr, "[gpu-shot] %-10s %8.3f ms  peak %8.3f%s\n",
                                gpu::kGpuPassRows[p].name,
                                renderer.timer.pass_ms(
                                    static_cast<gpu::GpuPass>(p)),
                                renderer.timer.pass_ms_max(
                                    static_cast<gpu::GpuPass>(p)),
                                mark);
                        }
                        std::fprintf(stderr,
                                     "[gpu-shot] frame      %8.3f ms  peak %8.3f"
                                     "  drop %u\n",
                                     renderer.timer.frame_ms(),
                                     renderer.timer.frame_ms_max(),
                                     renderer.timer.dropped());
                    }
                    if (reg.valid(player)) {
                        const Transform& tr = reg.get<Transform>(player);
                        const Controller& pc = reg.get<Controller>(player);
                        std::fprintf(stderr,
                                     "[shot-scene] floor %d  pos %.2f %.2f %.2f"
                                     "  yaw %.3f  pitch %.3f  ввод=%s"
                                     "  пиксели %ux%u  vr=%d crt=%d звук=%d\n",
                                     currentFloor, tr.pos.x, tr.pos.y, tr.pos.z,
                                     pc.yaw, pc.pitch,
                                     input.pinned() ? "заколочен" : "ЖИВОЙ",
                                     renderer.swap().extent.width,
                                     renderer.swap().extent.height,
                                     vrMode ? 1 : 0,
                                     renderer.crtEnabled ? 1 : 0,
                                     // Микшер синтезирует на главном потоке:
                                     // открытое устройство — тоже условие замера.
                                     audioSys.is_device_open() ? 1 : 0);
                    }
                    if (g_wallRing && g_wallSeen >= 64) {
                        float tmp[256];
                        const unsigned n = g_wallSeen < 256u ? g_wallSeen : 256u;
                        for (unsigned i = 0; i < n; ++i) tmp[i] = g_wallRing[i];
                        std::sort(tmp, tmp + n);
                        std::fprintf(stderr,
                                     "[cpu-shot] wall frame median %.3f ms  p90 "
                                     "%.3f  peak %.3f (over %u frames, "
                                     "first frame %.1f ms excluded)\n",
                                     tmp[n / 2], tmp[(n * 9) / 10], tmp[n - 1],
                                     n, g_wallFirstMs);
                    }
                    if (shotAction == "mag" && reg.valid(player)) {
                        const game::PlayerRanged* pr =
                            reg.try_get<game::PlayerRanged>(player);
                        unsigned mag = 0u;
                        if (const game::NpcRef* mr = reg.try_get<game::NpcRef>(player);
                            pr != nullptr && mr != nullptr && pool.valid(mr->id))
                            for (const game::ItemSlot& sl : pool.inventory(mr->id).slots)
                                if (sl.item == pr->hand[0].weapon) mag = game::charge_of(sl);
                        std::fprintf(stderr,
                                     "[mag] FINAL has=%d mag=%u weapon=%u "
                                     "shots=%u hits=%u rideDone=%d\n",
                                     pr ? 1 : 0, mag,
                                     pr ? static_cast<unsigned>(game::item_bits(
                                              pr->hand[0].weapon))
                                        : 0u,
                                     pr ? pr->shots : 0u, pr ? pr->hits : 0u,
                                     shotRideDone);
                        if (pr && mag == 7u && pr->shots == 42u &&
                            pr->hits == 13u)
                            std::fprintf(stderr, "[mag] PROOF=GREEN\n");
                        else
                            std::fprintf(stderr, "[mag] PROOF=RED\n");
                    }
                    if (shotAction == "net" && !shotNetDone) {
                        std::fprintf(stderr, "[net] PROOF=RED\n");
                        exitCode = 1;
                    }
                    std::fprintf(stderr,
                                 "[mesh] тела: %u тел -> %u экземпляров, после "
                                 "отсечения %u | пропы: %u, после отсечения %u\n",
                                 bodiesCollected, propPass.dynamic_count(),
                                 propPass.culled_count(gpu::MeshSet::Dynamic),
                                 propPass.total_instance_count(),
                                 propPass.culled_count(gpu::MeshSet::Static));
                    if (renderer.timer.supported())
                        std::fprintf(stderr,
                                     "gpu-ms: world %.3f bodies %.3f props %.3f "
                                     "sim %.3f hud %.3f frame %.3f  (bodies %u)\n",
                                     renderer.timer.pass_ms(gpu::GpuPass::World),
                                     renderer.timer.pass_ms(gpu::GpuPass::Bodies),
                                     renderer.timer.pass_ms(gpu::GpuPass::Props),
                                     renderer.timer.pass_ms(gpu::GpuPass::SimPhysics),
                                     renderer.timer.pass_ms(gpu::GpuPass::Hud),
                                     renderer.timer.frame_ms(),
                                     propPass.dynamic_count());
                    if (renderer.timer.supported())
                        std::fprintf(stderr,
                                     "gpu-ms-peak: world %.3f bodies %.3f props %.3f "
                                     "sim %.3f hud %.3f frame %.3f  (dropped %u)\n",
                                     renderer.timer.pass_ms_max(gpu::GpuPass::World),
                                     renderer.timer.pass_ms_max(gpu::GpuPass::Bodies),
                                     renderer.timer.pass_ms_max(gpu::GpuPass::Props),
                                     renderer.timer.pass_ms_max(gpu::GpuPass::SimPhysics),
                                     renderer.timer.pass_ms_max(gpu::GpuPass::Hud),
                                     renderer.timer.frame_ms_max(),
                                     renderer.timer.dropped());
                    if (!renderer.timer.supported())
                        std::fprintf(stderr,
                                     "gpu-ms: n/a (no timestamps, or "
                                     "GIGA_GPU_TIMER=0)\n");
                    running = false;
                }
            }
        }
    }

    for (std::size_t i = 0; i < game::kGeomWriterCount; ++i)
        if (g_geomStats.calls[i] != 0)
            std::fprintf(stderr,
                         "[geom] %s: записей %llu, клеток %llu, в неактивный "
                         "слой %llu\n",
                         game::kGeomWriterRows[i].name,
                         static_cast<unsigned long long>(g_geomStats.calls[i]),
                         static_cast<unsigned long long>(g_geomStats.cells[i]),
                         static_cast<unsigned long long>(
                             g_geomStats.foreign[i]));
    mask_churn_report(g_maskChurnFloor);
    gpu::write_device_report(device, "на выходе");

    // Завершаем фоновые потоки записи и бейка ДО разрушения статиков и Vulkan.
    nav.cancel();
    while (nav.baking()) {
        nav.step(simTick);
        SDL_Delay(2);
    }
    (void)nav.take_prebuilt();
    streamer.prebuild_cancel();
    if (!autoStand && !shotPath &&
        (shell.screen == AppScreen::Playing ||
         shell.screen == AppScreen::Pause) &&
        liftRide == LiftRide::Idle && reg.valid(player) &&
        reg.all_of<Controller>(player)) {
        (void)save_run_now(giga::app::AutosaveReason::CleanExit);
    }
    land_armed_autosave();
    flush_floor_write();
    flush_light_vis_store();

    hud.destroy();

    verletPass.destroy();
    mediumPass.destroy();
    cullPass.destroy();
    propPass.destroy();
    raymarchPass.destroy();
    voxelMirror.destroy();
    materialTex.destroy();
    lightGrid.destroy();
    renderer.destroy();
    device.destroy();
    audioSys.shutdown();
    SDL_DestroyWindow(window);
    SDL_Quit();
    return exitCode;
}
