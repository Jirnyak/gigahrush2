#include "game/condition_body.h"

#include "game/embody.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

namespace {

const Inventory* bag_of(const BodyView& v, Entity e) {
    const NpcRef* ref = v.reg->try_get<NpcRef>(e);
    if (ref == nullptr || !npc_ref_current(*v.pool, *ref)) return nullptr;
    return &v.pool->inventory(ref->id);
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
            if (const Inventory* inv = bag_of(v, who)) {
                const std::int64_t k =
                    ofRow ? inventory_count_of_row(*inv, item) : inventory_count(*inv, item);
                out = static_cast<std::int32_t>(k < INT32_MAX ? k : INT32_MAX);
            }
            return true;
        }
        case CondAtomKind::Attr: {
            if (a.attr >= kAttrCount) return false;
            if (const RpgStats* r = v.reg->try_get<RpgStats>(who)) out = r->attr[a.attr];
            return true;
        }
        case CondAtomKind::None:
        case CondAtomKind::BodyRungEnd:
        case CondAtomKind::Count:
            break;
    }
    return false;
}

}
