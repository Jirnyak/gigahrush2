#include "game/death.h"

#include <utility>
#include <vector>

#include "game/action.h"
#include "game/body_kind.h"
#include "game/body_pose.h"
#include "game/body_sheet.h"
#include "game/brain.h"
#include "game/container.h"
#include "game/deed.h"
#include "game/inventory.h"
#include "game/prop_system.h"
#include "game/rpg.h"

namespace giga::game {

DeathCause death_cause(const Registry& reg, Entity victim, const Dead& d) {
    if (d.killer == kWorldActor)
        return d.channel == static_cast<std::uint8_t>(kDamageChannels)
                   ? DeathCause::Attrition
                   : DeathCause::World;
    if (d.killer == victim) return DeathCause::Self;
    return reg.valid(d.killer) ? DeathCause::Body : DeathCause::Unknown;
}

void finalize_deaths(Registry& reg, const LevelStack& stack, NpcPool& pool, EventBus& bus,
                     std::uint64_t tick) {
    // Collect before destroying: mutating while iterating a view invalidates it.
    static thread_local std::vector<Entity> doomed;
    doomed.clear();
    for (auto e : reg.view<const Dead>()) doomed.push_back(e);

    for (Entity e : doomed) {
        const Dead& d = reg.get<const Dead>(e);

        // до гибели записи: после неё лист тела уже не спросить
        const BodySheetView dying = body_sheet(std::as_const(reg), pool, e);
        const ObjectRef victimRef = body_ref(pool, dying);
        const std::uint32_t price = d.killer != e ? kill_price(dying) : 0u;
        const Inventory spilledInv = dying.bag != nullptr ? *dying.bag : Inventory{};
        if (const NpcRef* n = reg.try_get<const NpcRef>(e);
            n != nullptr && npc_ref_current(pool, *n) && pool.alive(n->id)) {
            for (ItemSlot& s : pool.inventory(n->id).slots) s = ItemSlot{};
            pool.kill(n->id);
        }

        if (const Transform* vt = reg.try_get<Transform>(e))
            deed_publish(bus, Deed{victimRef, 0, kVerbKill}, d.killer, vt->pos, tick, price, 0,
                         DeedRefusal::None, e);

        reg.remove<GodMode>(e);
        reg.remove<NoClip>(e);

        if (reg.valid(e)) {
            kind_drop(reg, e);
            reg.remove<Bag>(e);
            if (reg.all_of<Acting>(e)) reg.remove<Acting>(e);
            reg.remove<Dead>(e);
            brain_drop(reg, e);

            if (const Transform* btr = reg.try_get<const Transform>(e)) {
                const LayerId layer = btr->layer;
                const GravityFrame gf =
                    stack.valid(layer) ? steer_frame_of(&stack.layer(layer).gravity())
                                       : regime_frame(GravityRegime::Zero);
                FormBodyRow body;
                const AABB* box = reg.try_get<const AABB>(e);
                body.scale = body_scale(gf, box != nullptr ? box->half : AABB{}.half);
                if (const Motor* m = reg.try_get<const Motor>(e); m != nullptr && m->stroke > 0.0f)
                    body.scale.H = m->stroke;
                const Mass* own = reg.try_get<const Mass>(e);
                // Звенья весят тело без ноши: ноша умершего легла в сумку трупа и весит как её содержимое
                body.kg = own != nullptr ? own->kg - own->load : Mass{}.kg;
                const Renderable* rend = reg.try_get<const Renderable>(e);
                const vec3 lit = rend != nullptr ? rend->color : Renderable{}.color;
                body.colour = vec3{lit.x * 0.35f, lit.y * 0.35f, lit.z * 0.40f};
                if (const BodyPlan* plan = reg.try_get<const BodyPlan>(e)) body.form = plan->form;
                if (const Appearance* ap = reg.try_get<const Appearance>(e)) {
                    body.lookSeed = ap->seed;
                    body.silhouette = ap->silhouette;
                    body.sex = ap->sex;
                    body.age = ap->age;
                    body.faction = ap->faction;
                    body.hair = static_cast<std::uint8_t>(ap->hairLayer);
                }
                spawn_form_segments(reg, layer, body, {}, e);
            }
            // Масса тела разошлась по звеньям: оставшись на корне, она спорила бы с массой его звена
            reg.remove<Mass>(e);

            Container& lootBox = reg.get_or_emplace<Container>(e);
            for (const ItemSlot& s : spilledInv.slots) {
                if (s.item == kInvalidItem || s.count == 0) continue;
                const std::uint16_t left = inventory_give(lootBox.inv, s.item, s.count, s.charge);
                publish_item_supply(reg, e, s.item, static_cast<std::int32_t>(s.count - left));
            }

            reg.emplace_or_replace<Corpse>(e);
            reg.emplace_or_replace<Interactable>(e, Interactable{interact_row("corpse")});

        }

    }
}

}
