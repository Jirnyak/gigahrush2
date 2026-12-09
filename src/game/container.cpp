#include "game/container.h"

#include <cmath>

#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/event_bus.h"
#include "game/interactor.h"
#include "game/prop_system.h"
#include "game/room.h"
#include "world/gravity.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

constexpr vec3 kOpenColour{0.16f, 0.18f, 0.15f};

std::uint32_t supply_cell_of(const vec3& pos) {
    return pack_event_cell(cell_of_metres(pos.x), cell_of_metres(pos.y),
                           cell_of_metres(pos.z));
}

RoomId room_of_cell(const FloorRooms& fr, std::uint32_t cell) {
    int cx = 0, cy = 0, cz = 0;
    unpack_event_cell(cell, cx, cy, cz);
    return room_at(fr, cx, cy, cz);
}

void move_supply(EventBus& bus, std::uint32_t was, std::uint32_t now,
                 ItemId item, std::uint16_t count) {
    if (!item_valid(item) || count == 0) return;
    const std::int32_t n = static_cast<std::int32_t>(count);
    bus.publish(EventType::ContainerSupply, was, item_bits(item),
                static_cast<std::uint32_t>(-n));
    bus.publish(EventType::ContainerSupply, now, item_bits(item),
                static_cast<std::uint32_t>(n));
}

std::uint16_t transfer_slot(Registry& reg, Entity box, ItemSlot& src,
                            Inventory& dst, std::uint16_t want,
                            std::int32_t sign, EventBus* bus) {
    if (!item_valid(src.item) || src.count == 0 || want == 0) return 0;
    const std::uint16_t n = want < src.count ? want : src.count;
    const std::uint16_t moved = static_cast<std::uint16_t>(
        n - inventory_give(dst, src.item, n, src.charge));
    if (moved == 0) return 0;
    if (container_lock(reg, box) == kNoCond)
        publish_item_supply(reg, box, src.item,
                            sign * static_cast<std::int32_t>(moved), bus);
    src.count = static_cast<std::uint16_t>(src.count - moved);
    if (src.count == 0) src = ItemSlot{};
    return moved;
}

} // namespace

void publish_item_supply(Registry& reg, Entity holder, ItemId item,
                         std::int32_t delta, EventBus* bus) {
    if (delta == 0 || !reg.valid(holder)) return;
    std::uint32_t cell = 0;
    if (const SupplyCell* sc = reg.try_get<SupplyCell>(holder)) {
        cell = sc->cell;
    } else {
        const Transform* t = reg.try_get<const Transform>(holder);
        if (t == nullptr) return;
        cell = supply_cell_of(t->pos);
        reg.emplace<SupplyCell>(holder, SupplyCell{cell});
    }
    if (!supply_open(reg.ctx().find<FloorRooms>())) return;
    EventBus* out = bus != nullptr ? bus : reg.ctx().find<EventBus>();
    if (out == nullptr) return;
    out->publish(EventType::ContainerSupply, cell, item_bits(item),
                 static_cast<std::uint32_t>(delta));
}

void supply_cells_book(Registry& reg, LayerId layer) {
    for (auto [e, c, t] : reg.view<const Container, const Transform>().each())
        if (t.layer == layer)
            reg.emplace_or_replace<SupplyCell>(e, SupplyCell{supply_cell_of(t.pos)});
    for (auto [e, p, t] : reg.view<const Pickup, const Transform>().each())
        if (t.layer == layer)
            reg.emplace_or_replace<SupplyCell>(e, SupplyCell{supply_cell_of(t.pos)});
}

std::uint32_t supply_cells_follow(Registry& reg, LayerId layer, EventBus& bus) {
    const FloorRooms* fr = reg.ctx().find<FloorRooms>();
    std::uint32_t moved = 0;
    for (auto [e, sc, t] :
         reg.view<SupplyCell, const Transform>(entt::exclude<StaticPropTag>).each()) {
        if (t.layer != layer) continue;
        const std::uint32_t now = supply_cell_of(t.pos);
        if (now == sc.cell) continue;
        const std::uint32_t was = sc.cell;
        sc.cell = now;
        if (fr != nullptr && room_of_cell(*fr, was) == room_of_cell(*fr, now))
            continue;
        ++moved;
        if (const Pickup* p = reg.try_get<const Pickup>(e))
            move_supply(bus, was, now, p->item, p->count);
        const Container* c = reg.try_get<const Container>(e);
        if (c == nullptr || container_lock(reg, e) != kNoCond) continue;
        for (const ItemSlot& s : c->inv.slots)
            move_supply(bus, was, now, s.item, s.count);
    }
    return moved;
}

bool container_mark_opened(Registry& reg, Entity e, Container& c) {
    c.opened = true;
    if (!reg.valid(e)) return false;
    Renderable* r = reg.try_get<Renderable>(e);
    if (r == nullptr) return false;
    if (r->color.x == kOpenColour.x && r->color.y == kOpenColour.y &&
        r->color.z == kOpenColour.z)
        return false;
    r->color = kOpenColour;
    return true;
}

CondId container_lock(const Registry& reg, Entity e) {
    return interact_lock(reg, e);
}

std::uint16_t container_take_slot(Registry& reg, Entity box, Inventory& to,
                                  int slot, std::uint16_t want,
                                  EventBus* bus) {
    if (!reg.valid(box) || slot < 0 || slot >= kInvSlots) return 0;
    Container* c = reg.try_get<Container>(box);
    if (c == nullptr || !reg.all_of<Transform>(box)) return 0;
    return transfer_slot(reg, box, c->inv.slots[slot], to, want, -1, bus);
}

std::uint16_t container_put(Registry& reg, Entity box, ItemSlot& from,
                            std::uint16_t want, EventBus* bus) {
    if (!reg.valid(box)) return 0;
    Container* c = reg.try_get<Container>(box);
    if (c == nullptr || !reg.all_of<Transform>(box)) return 0;
    return transfer_slot(reg, box, from, c->inv, want, +1, bus);
}

namespace {

vec3 axis_unit(int a, float sign) {
    return vec3{a == 0 ? sign : 0.0f, a == 1 ? sign : 0.0f,
                a == 2 ? sign : 0.0f};
}

bool vec3_ok(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

std::uint32_t container_spill(Registry& reg, Entity box, const vec3& impulse,
                              EventBus* bus, std::uint32_t seed,
                              const World* world) {
    if (!reg.valid(box)) return 0u;
    Container* c = reg.try_get<Container>(box);
    const Transform* tr = reg.try_get<const Transform>(box);
    if (c == nullptr || tr == nullptr) return 0u;

    const LayerId layer = tr->layer;
    const vec3 origin = tr->pos;
    const bool wasUnlocked = (container_lock(reg, box) == kNoCond);
    const GravityFrame gf =
        world != nullptr ? steer_frame_of(&world->gravity()) : GravityFrame{};
    const vec3 up = axis_unit(gf.axis, static_cast<float>(gf.upSign));
    const vec3 tanA = axis_unit(gf.tanA, 1.0f);
    const vec3 tanB = axis_unit(gf.tanB, 1.0f);
    const vec3 baseVel = vec3_ok(impulse) ? impulse * 0.35f : vec3{};

    // Золотой угол (2π / φ²) разносит выпавшие вещи по кругу без наложения
    constexpr float kGoldenAngleRad = 2.39996323f;
    constexpr float kSpillRadiusM = 0.22f;
    constexpr float kSpillLiftM = 0.15f;
    constexpr float kSpillUpSpeedMps = 1.2f;
    constexpr float kSpillTanSpeedMps = 0.65f;

    std::uint32_t spilled = 0u;
    for (int i = 0; i < kInvSlots; ++i) {
        ItemSlot sl = c->inv.slots[i];
        if (!item_valid(sl.item) || sl.count == 0u) continue;

        const std::uint32_t h =
            giga::hash_u32(seed ^ static_cast<std::uint32_t>(i) * 0x9E3779B9u ^
                           item_bits(sl.item));
        const float ang = static_cast<float>(spilled) * kGoldenAngleRad +
                          static_cast<float>(h & 0xFFu) * (1.0f / 256.0f);
        const float ca = std::cos(ang);
        const float sa = std::sin(ang);
        const float radial =
            kSpillRadiusM *
            (0.45f + 0.55f * static_cast<float>((h >> 8) & 0xFFu) / 255.0f);
        const vec3 offset =
            tanA * (ca * radial) + tanB * (sa * radial) + up * kSpillLiftM;
        const vec3 itemPos = wrap_pos(origin + offset, kWorldExtent);
        const vec3 itemVel = baseVel + up * kSpillUpSpeedMps +
                             (tanA * ca + tanB * sa) * kSpillTanSpeedMps;
        const float massKg = static_cast<float>(item_def(sl.item).massG) *
                             0.001f * static_cast<float>(sl.count);

        const Entity pk = spawn_prop_body(reg, layer, itemPos, itemVel, quat{},
                                          item_def(sl.item).prop, massKg);
        if (pk == entt::null) continue;
        reg.emplace<Pickup>(pk, Pickup{sl.item, sl.count, sl.charge});
        reg.emplace_or_replace<Mass>(pk, Mass{massKg});
        attach_prop_interact(reg, pk, InteractId::Loot);
        if (wasUnlocked)
            publish_item_supply(reg, box, sl.item,
                                -static_cast<std::int32_t>(sl.count), bus);
        publish_item_supply(reg, pk, sl.item,
                            static_cast<std::int32_t>(sl.count), bus);

        c = reg.try_get<Container>(box);
        if (c == nullptr) break;
        c->inv.slots[i] = ItemSlot{};
        ++spilled;
    }
    return spilled;
}

std::uint32_t destroy_prop_and_spill(Registry& reg, World* world, Entity prop,
                                     const vec3& impulse, EventBus& bus,
                                     ParticleBurstQueue* bursts,
                                     std::vector<std::uint32_t>* dirtyCells,
                                     std::uint32_t seed) {
    if (!reg.valid(prop)) return 0u;
    const std::uint32_t spilled =
        container_spill(reg, prop, impulse, &bus, seed, world);
    destroy_prop(reg, world, prop, impulse, bus, bursts, dirtyCells, seed);
    return spilled;
}

PropDamageResult damage_prop_and_spill(Registry& reg, World* world, Entity prop,
                                       std::int16_t dmg, const vec3& impulse,
                                       EventBus& bus,
                                       ParticleBurstQueue* bursts,
                                       std::vector<std::uint32_t>* dirtyCells,
                                       std::uint32_t seed,
                                       Entity* outBurstProp) {
    const PropDamageResult res = prop_damage(
        reg, world, prop, dmg, impulse, bus, bursts, dirtyCells, seed,
        outBurstProp, /*destroyOnZero=*/false);
    if (res.broken && !res.armedBlast && reg.valid(prop)) {
        (void)container_spill(reg, prop, impulse, &bus, seed, world);
        destroy_prop(reg, world, prop, impulse, bus, bursts, dirtyCells, seed);
    }
    return res;
}

std::uint32_t anchor_validate_and_spill(
    Registry& reg, World& world, LayerId layer, EventBus& bus,
    const std::vector<std::uint32_t>& dirtyCells, ParticleBurstQueue* bursts,
    std::uint32_t seed, std::vector<std::uint32_t>* matterDirty) {
    static thread_local std::vector<Entity> deadCarriers;
    deadCarriers.clear();
    const std::uint32_t count = anchor_validate_step(
        reg, world, layer, bus, dirtyCells, bursts, seed, matterDirty,
        &deadCarriers);
    for (std::size_t i = 0; i < deadCarriers.size(); ++i) {
        const Entity ce = deadCarriers[i];
        if (!reg.valid(ce)) continue;
        const std::uint32_t s =
            seed ^ static_cast<std::uint32_t>(i) * 0x9E3779B9u;
        (void)container_spill(reg, ce, vec3{}, &bus, s, &world);
        destroy_prop(reg, &world, ce, vec3{}, bus, bursts, matterDirty, s);
    }
    return count;
}

} // namespace giga::game
