#include "app/app_floor_setup.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

#include "app/app_light_bridge.h"
#include "app/app_prof_stats.h"
#include "ecs/components.h"
#include "game/ai.h"
#include "game/container.h"
#include "game/door.h"
#include "game/faction.h"
#include "game/floor_catalog.h"
#include "game/floor_crates.h"
#include "game/floor_dress.h"
#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/interactor.h"
#include "game/item_instance.h"
#include "game/mob_spawn.h"
#include "game/network.h"
#include "game/prop_system.h"
#include "game/ranged_pick.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/room_supply.h"
#include "game/samosbor.h"
#include "game/wander.h"
#include "render/gpu_light_grid.h"
#include "sim/physics.h"
#include "world/world.h"

namespace giga::app {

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

void npc_title(const game::NpcPool& pool, game::NpcId id, char* out,
               std::size_t cap) {
    if (!out || cap == 0) return;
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

std::uint32_t refresh_floor_containers(Registry& reg, const World& world,
                                       int floorNumber, LayerId layer,
                                       game::ItemInstances& instances) {
    std::vector<Entity> old_;
    for (auto e : reg.view<const game::Container, const Transform>())
        if (reg.get<const Transform>(e).layer == layer) old_.push_back(e);
    for (Entity e : old_) reg.destroy(e);

    return game::spawn_floor_containers(
        reg, world, floorNumber, game::floor_spec(kind_for_floor(floorNumber)),
        layer,
        0xC0FFEEu ^ static_cast<std::uint32_t>(floorNumber) * 0x9e3779b9u,
        64, &instances);
}

std::uint32_t refresh_floor_mobs(Registry& reg, const World& world,
                                 int floorNumber, LayerId layer,
                                 std::uint64_t tick) {
    game::despawn_layer_mobs(reg, layer);
    const game::FloorKind kind = kind_for_floor(floorNumber);
    const game::FloorSpec& spec = game::floor_spec(kind);
    const std::uint32_t count = game::spawn_floor_mobs(
        reg, world, floorNumber, game::danger_for_hostility(spec.hostility),
        layer,
        0xB0B5EEDu ^ static_cast<std::uint32_t>(floorNumber) * 0x9e3779b9u,
        tick, kMobSpawnCap);

    std::uint32_t heads = 0, standing = 0, inSolid = 0, inAir = 0;
    for (auto e : reg.view<const game::MobRef, const Transform, const AABB>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        ++heads;
        const StandProbe p =
            stand_probe(world, tr.pos, reg.get<const AABB>(e).half);
        if (!p.fits)
            ++inSolid;
        else if (!p.supported)
            ++inAir;
        else
            ++standing;
    }
    std::fprintf(stderr,
                 "[mobs] этаж %d: голов %u, стоят %u, в тверди %u, в "
                 "воздухе %u\n",
                 floorNumber, heads, standing, inSolid, inAir);
    return count;
}

std::uint32_t seed_floor_props(Registry& reg, const World& world,
                               int floorNumber, LayerId layer,
                               std::uint32_t padicSeed,
                               const game::FloorRooms& rooms,
                               std::uint64_t tick,
                               game::NetworkTopology* network) {
    const game::FloorSpec* spec = spec_for_floor(floorNumber);
    if (!spec) return 0u;
    const std::uint32_t wallSeed =
        1337u ^ (static_cast<std::uint32_t>(floorNumber) * 0x9e3779b9u);
    std::uint32_t count = game::seed_wall_interactables(
        reg, world, layer, wallSeed, spec->wallDevices, game::kMaxDeviceBands);
    std::fprintf(stderr, "[props] wall devices seeded: %u\n", count);

    const std::uint32_t nStations = game::seed_floor_standing_devices(
        reg, world, layer, wallSeed, spec->floorDevices, game::kMaxDeviceBands);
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

void report_floor_places(const Registry& reg, const game::FloorRooms& rooms,
                         LayerId layer, int floorNumber) {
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

void begin_floor_nav(const World& world, int floorNumber,
                     game::RebakeScheduler& bake,
                     LightBridgeState& lightBridge, FrameMark& frameMark,
                     const game::FloorRooms* rooms, const game::Doors* doors,
                     bool lightAsync, const game::NetworkTopology* network) {
    const game::FloorKind kind = kind_for_floor(floorNumber);
    frameMark.floorEntry = true;
    bake.set_light_table(lightBridge.lampTable.lamps.data(),
                         lightBridge.lampTable.lamps.size(),
                         gpu::kGridCellSlots, lightBridge.staticTableGen);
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
    const std::uint32_t n = game::wander_init(reg, layer);
    const std::uint32_t aiCount = game::ai_init(reg, layer);
    std::fprintf(stderr,
                 "[nav] bake zones %.0f ms | resident %.1f MiB | "
                 "%u residents given legs | %u AI brains attached "
                 "(async, off the main thread)\n",
                 bake.last_zones_ms(),
                 static_cast<double>(bake.resident_bytes()) / (1024.0 * 1024.0),
                 n, aiCount);
    return n;
}

void log_population_armament(const game::NpcPool& pool) {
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
        for (const game::ItemSlot& sl : inv.slots) {
            if (game::ranged_for_item(sl.item) &&
                !game::ranged_is_thrown(sl.item)) {
                gun = sl.item;
                break;
            }
        }
        if (gun == game::kInvalidItem) continue;
        ++armed[f];
        const game::ItemId ammo = game::ranged_for_item(gun)->ammo;
        for (const game::ItemSlot& sl : inv.slots) {
            if (sl.item == ammo && sl.count > 0) {
                ++loaded[f];
                break;
            }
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

} // namespace giga::app
