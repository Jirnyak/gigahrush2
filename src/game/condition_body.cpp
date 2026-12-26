#include "game/anomaly_table.h"
#include "game/condition_body.h"

#include <cmath>
#include <type_traits>

#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/body_sheet.h"
#include "game/effect_slots.h"
#include "game/equip.h"
#include "game/item_table.h"
#include "game/light_vis_bake.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/room.h"
#include "game/room_supply.h"
#include "game/rpg.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

static_assert(std::is_same_v<LayerId, std::uint32_t>);

namespace {

std::int32_t clamp_count(std::int64_t k) {
    return static_cast<std::int32_t>(k < INT32_MAX ? k : INT32_MAX);
}

bool on_live_layer(const BodyView& v, Entity who) {
    const Transform* tr = v.reg->try_get<const Transform>(who);
    return v.liveLayer != nullptr && tr != nullptr && tr->layer == *v.liveLayer;
}

const FloorRooms* live_rooms(const BodyView& v, Entity who) {
    return on_live_layer(v, who) ? v.reg->ctx().find<FloorRooms>() : nullptr;
}

std::int32_t medium_points(const World& w, const vec3& pos, const vec3& half, const vec3& eye,
                           CellType mat) {
    const GravityFrame gf = steer_frame_of(&w.gravity());
    const float h = gf.axis == 0 ? half.x : gf.axis == 1 ? half.y : half.z;
    vec3 feet = pos;
    const float down = -static_cast<float>(gf.upSign) * (h - 0.5f * kVoxelSize);
    if (gf.axis == 0) feet.x += down;
    else if (gf.axis == 1) feet.y += down;
    else feet.z += down;
    const vec3 pts[3] = {feet, pos, eye};
    std::int32_t n = 0;
    for (const vec3& p : pts)
        if (atom_at(w, p) == mat) ++n;
    return n;
}

}

bool body_answer(const BodyView& v, const CondAtom& a, const CondWho& subject, ItemId ctxItem,
                 std::int32_t& out) {
    out = 0;
    NpcId rec = kInvalidNpc;
    if (!cond_subject(v, subject, rec)) return false;
    const Entity who = subject.body;
    if (who == entt::null && !cond_atom_of_record(a.kind)) return false;
    const Inventory* bag = rec != kInvalidNpc ? &v.pool->inventory(rec) : nullptr;
    const RpgStats* sheet =
        who != entt::null ? body_sheet(*v.reg, *v.pool, who).rpg : &v.pool->rpg(rec);
    switch (a.kind) {
        case CondAtomKind::Bag: {
            ItemId item = kInvalidItem;
            bool ofRow = false;
            if (is_row(a.obj, RowTable::Items)) {
                item = item_of(a.obj);
                ofRow = true;
            } else if (a.obj.kind == ObjectKind::CtxItem) {
                item = ctxItem;
            }
            if (!item_valid(item)) return false;
            if (bag != nullptr)
                out = clamp_count(ofRow ? inventory_count_of_row(*bag, item)
                                        : inventory_count(*bag, item));
            return true;
        }
        case CondAtomKind::Attr: {
            if (a.arg >= kAttrCount) return false;
            if (sheet != nullptr) {
                EffectMask held;
                if (who != entt::null)
                    body_held(*v.reg, &v, who, v.tick != nullptr ? *v.tick : ~std::uint64_t{0},
                              held);
                else
                    perk_effects(*sheet, held);
                out = static_cast<std::int32_t>(held_quantity(sheet, held, attr_quantity(a.arg)));
            }
            return true;
        }
        case CondAtomKind::Level: {
            if (sheet != nullptr) out = sheet->level;
            return true;
        }
        case CondAtomKind::Perk: {
            if (a.arg >= kPerkCount) return false;
            if (sheet != nullptr) out = has_perk(*sheet, static_cast<PerkId>(a.arg)) ? 1 : 0;
            return true;
        }
        case CondAtomKind::Worn: {
            const ItemId row = item_of(a.obj);
            if (!item_valid(row)) return false;
            const Inventory* inv = bag;
            const Equipped* eq = v.reg->try_get<const Equipped>(who);
            if (inv == nullptr || eq == nullptr) return true;
            for (std::size_t r = 0; r < kPersonSlots; ++r) {
                const int idx = equipped_intact_index(*inv, *eq, slot_of_row(r));
                if (idx >= 0 && item_row(inv->slots[idx].item) == item_row(row)) ++out;
            }
            return true;
        }
        case CondAtomKind::Faction: {
            const std::uint16_t row = who != entt::null ? body_sheet(*v.reg, *v.pool, who).side.row
                                                        : v.pool->faction(rec);
            out = row == a.arg ? 1 : 0;
            return true;
        }
        case CondAtomKind::Persona: {
            out = rec != kInvalidNpc && rec == a.arg ? 1 : 0;
            return true;
        }
        case CondAtomKind::Room:
        case CondAtomKind::Offers: {
            const FloorRooms* fr = live_rooms(v, who);
            if (fr == nullptr) return false;
            const RoomId room = room_at_pos(*fr, v.reg->get<const Transform>(who).pos);
            if (a.kind == CondAtomKind::Room)
                out = room != kNoRoom && (fr->room_tags(room) >> a.arg & 1u) != 0 ? 1 : 0;
            else
                out = room_offers(*fr, room, static_cast<VerbId>(a.arg)) ? 1 : 0;
            return true;
        }
        case CondAtomKind::Anomaly: {
            if (v.stack == nullptr || !on_live_layer(v, who)) return false;
            const Transform& tr = v.reg->get<const Transform>(who);
            if (!v.stack->valid(tr.layer)) return false;
            const Field<std::uint8_t>* field = v.stack->layer(tr.layer).cached_anomaly();
            if (field == nullptr) return true;
            const std::uint8_t here = field->at(cell_of_metres(tr.pos.x),
                                                cell_of_metres(tr.pos.y),
                                                cell_of_metres(tr.pos.z));
            if (here == 0) return true;
            const std::uint32_t row = here - 1u;
            out = a.arg < kAnomalyModeBase
                      ? (row == a.arg ? 1 : 0)
                      : static_cast<std::int32_t>(
                            kAnomalyModeMask[a.arg - kAnomalyModeBase] >> row & 1u);
            return true;
        }
        case CondAtomKind::Medium: {
            const Transform* tr = v.reg->try_get<const Transform>(who);
            if (v.stack == nullptr || tr == nullptr || !v.stack->valid(tr->layer)) return false;
            const AABB* box = v.reg->try_get<const AABB>(who);
            out = medium_points(v.stack->layer(tr->layer), tr->pos,
                                box != nullptr ? box->half : AABB{}.half,
                                body_sight(*v.reg, who).pos, static_cast<CellType>(a.arg));
            return true;
        }
        case CondAtomKind::Light: {
            if (v.lightVis == nullptr || v.lamps == nullptr || v.stack == nullptr ||
                !on_live_layer(v, who) || !v.lightVis->valid())
                return false;
            const Transform& tr = v.reg->get<const Transform>(who);
            // сотые: лампочка Ильича (яркость 1,8, R 12 м, тёплый цвет) в 3 м от тела — 81
            constexpr float kLightHundredths = 100.0f;
            out = static_cast<std::int32_t>(std::lround(
                light_at(*v.lightVis, *v.lamps, v.stack->layer(tr.layer).grid(), tr.pos) *
                kLightHundredths));
            return true;
        }
        case CondAtomKind::None:
        case CondAtomKind::BodyRungEnd:
        case CondAtomKind::Relation:
        case CondAtomKind::Debt:
        case CondAtomKind::Deed:
        case CondAtomKind::ChronicleFloor:
        case CondAtomKind::Count:
            break;
    }
    return false;
}

bool cond_holds_body(const BodyView& v, CondId cond, const CondWho& self) {
    if (cond == kNoCond) return true;
    if (cond >= kCondCount) return false;
    for (const CondAtom& a : kCondTable[cond].atoms) {
        if (a.kind == CondAtomKind::None) break;
        std::int32_t n = 0;
        if (!cond_atom_on_body_rung(a.kind) || a.role != CondRole::Self ||
            !body_answer(v, a, self, kInvalidItem, n) || (n >= a.n) == a.negate)
            return false;
    }
    return true;
}

const BodyView* body_view_of(const Registry& reg) {
    const BodyView* const* p = reg.ctx().find<const BodyView*>();
    return p != nullptr ? *p : nullptr;
}

void body_held(const Registry& reg, const BodyView* view, Entity e, std::uint64_t tick,
               EffectMask& held) {
    if (view != nullptr && view->pool != nullptr)
        if (const RpgStats* rs = body_sheet(reg, *view->pool, e).rpg) perk_effects(*rs, held);
    if (const EffectSlots* s = reg.try_get<const EffectSlots>(e))
        for (std::size_t i = 0; i < kTimedEffectCount; ++i)
            if (tick < s->until[i]) effect_mask_add(held, kTimedEffects[i]);
    if (view == nullptr || view->pool == nullptr) return;
    const NpcRef* ref = reg.try_get<const NpcRef>(e);
    const Equipped* eq = reg.try_get<const Equipped>(e);
    if (ref == nullptr || eq == nullptr || !npc_ref_current(*view->pool, *ref) ||
        !view->pool->alive(ref->id))
        return;
    const Inventory& inv = view->pool->inventory(ref->id);
    for (std::size_t r = 0; r < kPersonSlots; ++r) {
        const int idx = equipped_intact_index(inv, *eq, slot_of_row(r));
        if (idx < 0) continue;
        for (const EffectId id : item_effects(inv.slots[idx].item))
            if (id < kEffectCount && kEffectTable[id].durTicks == 0) effect_mask_add(held, id);
    }
}

}

