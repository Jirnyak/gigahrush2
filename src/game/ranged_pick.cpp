#include "game/ranged_pick.h"

#include "game/ranged_table.h"
#include "game/prop_table.h"

namespace giga::game {

// Hand-written sibling of the generated table, so re-running the generator cannot
// clobber it. Same split as [weapon_table.h]'s helpers.
ItemId equipped_ranged(const Inventory& inv, const Equipped* eq) {
    if (eq) {
        // ДВЕ РУКИ (two-hands.md): огнестрел ищется в обеих, ЛКМ первой.
        for (int r = 0; r < 2; ++r) {
            const ItemId chosen = equipped_hand(inv, *eq, r == 1);
            if (ranged_for_item(chosen) && !ranged_is_thrown(chosen))
                return chosen;
        }
        return kInvalidItem;
    }
    ItemId best = kInvalidItem;
    float bestDps = 0.0f;
    for (const ItemSlot& sl : inv.slots) {
        if (!item_valid(sl.item) || sl.count == 0) continue;
        const RangedDef* d = ranged_for_item(sl.item);
        if (!d) continue;
        if (ranged_is_thrown(sl.item)) continue;
        const float dps = ranged_dps(*d);
        if (dps > bestDps) {
            bestDps = dps;
            best = sl.item;
        }
    }
    return best;
}

ItemId equipped_throwable(const Inventory& inv) {
    ItemId best = kInvalidItem;
    float bestScore = 0.0f;
    for (const ItemSlot& sl : inv.slots) {
        if (!item_valid(sl.item) || sl.count == 0) continue;
        const RangedDef* d = ranged_for_item(sl.item);
        if (!d || !ranged_is_thrown_prop(*d)) continue;
        // Тот же предикат, что у equipped_ranged, наоборот: иначе оружие невыбираемо или выбрано дважды
        if (!ranged_is_thrown(sl.item)) continue;
        const PropId pid = static_cast<PropId>(d->projProp);
        if (!prop_valid(pid)) continue;
        const PropDef& pd = prop_def(pid);
        const float v = prop_blast_mps(pd);
        const float score = 0.5f * static_cast<float>(pd.fillG) * 0.001f * v * v + 1.0f;
        if (score > bestScore) {
            bestScore = score;
            best = sl.item;
        }
    }
    return best;
}

} // namespace giga::game
