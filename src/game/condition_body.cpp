#include "game/condition_body.h"

#include <type_traits>

#include "ecs/components.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/npc_pool.h"
#include "game/prey.h"
#include "game/room.h"
#include "game/room_supply.h"
#include "game/rpg.h"
#include "game/samosbor.h"
#include "world/level_stack.h"

namespace giga::game {

static_assert(std::is_same_v<LayerId, std::uint32_t>);

namespace {

const NpcRef* record_of(const BodyView& v, Entity e) {
    const NpcRef* ref = v.reg->try_get<NpcRef>(e);
    return ref != nullptr && npc_ref_current(*v.pool, *ref) ? ref : nullptr;
}

const Inventory* bag_of(const BodyView& v, Entity e) {
    const NpcRef* ref = record_of(v, e);
    return ref != nullptr ? &v.pool->inventory(ref->id) : nullptr;
}

std::int32_t clamp_count(std::int64_t k) {
    return static_cast<std::int32_t>(k < INT32_MAX ? k : INT32_MAX);
}

bool on_live_layer(const BodyView& v, Entity who) {
    const Transform* tr = v.reg->try_get<Transform>(who);
    return v.liveLayer != nullptr && tr != nullptr && tr->layer == *v.liveLayer;
}

const FloorRooms* live_rooms(const BodyView& v, Entity who) {
    return on_live_layer(v, who) ? v.reg->ctx().find<FloorRooms>() : nullptr;
}

}

bool body_answer(const BodyView& v, const CondAtom& a, Entity who, ItemId ctxItem,
                 std::int32_t& out) {
    out = 0;
    if (v.reg == nullptr || v.pool == nullptr || !v.reg->valid(who)) return false;
    switch (a.kind) {
        case CondAtomKind::Bag: {
            ItemId item = kInvalidItem;
            bool ofRow = false;
            if (a.obj.kind == ObjectKind::Item) {
                item = item_of_row(a.obj.id);
                ofRow = true;
            } else if (a.obj.kind == ObjectKind::CtxItem) {
                item = ctxItem;
            }
            if (!item_valid(item)) return false;
            if (const Inventory* inv = bag_of(v, who))
                out = clamp_count(ofRow ? inventory_count_of_row(*inv, item)
                                        : inventory_count(*inv, item));
            return true;
        }
        case CondAtomKind::Attr: {
            if (a.arg >= kAttrCount) return false;
            if (const RpgStats* r = v.reg->try_get<RpgStats>(who)) out = r->attr[a.arg];
            return true;
        }
        case CondAtomKind::Level: {
            if (const RpgStats* r = v.reg->try_get<RpgStats>(who)) out = r->level;
            return true;
        }
        case CondAtomKind::Perk: {
            if (a.arg >= kPerkCount) return false;
            if (const RpgStats* r = v.reg->try_get<RpgStats>(who))
                out = has_perk(*r, static_cast<PerkId>(a.arg)) ? 1 : 0;
            return true;
        }
        case CondAtomKind::Worn: {
            const ItemId row = item_of_row(a.obj.id);
            if (a.obj.kind != ObjectKind::Item || !item_valid(row)) return false;
            const Inventory* inv = bag_of(v, who);
            const Equipped* eq = v.reg->try_get<Equipped>(who);
            if (inv == nullptr || eq == nullptr) return true;
            for (const EquipSlot s : {EquipSlot::Weapon, EquipSlot::Armor, EquipSlot::Tool}) {
                const ItemId it = equipped_item(*inv, *eq, s);
                if (item_valid(it) && item_row(it) == item_row(row)) ++out;
            }
            return true;
        }
        case CondAtomKind::Faction: {
            if (const NpcRef* ref = record_of(v, who))
                out = body_row(*v.pool, ref->id) == a.arg ? 1 : 0;
            return true;
        }
        case CondAtomKind::Room:
        case CondAtomKind::Offers: {
            const FloorRooms* fr = live_rooms(v, who);
            if (fr == nullptr) return false;
            const RoomId room = room_at_pos(*fr, v.reg->get<Transform>(who).pos);
            if (a.kind == CondAtomKind::Room)
                out = room != kNoRoom && (fr->room_tags(room) >> a.arg & 1u) != 0 ? 1 : 0;
            else
                out = room_offers(*fr, room, static_cast<VerbId>(a.arg)) ? 1 : 0;
            return true;
        }
        case CondAtomKind::Samosbor: {
            if (v.samosbor == nullptr || !on_live_layer(v, who)) return false;
            out = v.samosbor->phase == a.arg ? 1 : 0;
            return true;
        }
        case CondAtomKind::None:
        case CondAtomKind::BodyRungEnd:
        case CondAtomKind::Relation:
        case CondAtomKind::Deed:
        case CondAtomKind::Count:
            break;
    }
    return false;
}

}
