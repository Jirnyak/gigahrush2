#include <cmath>
#include <cstring>

#include "game/condition_body.h"
#include "game/damage_channel.h"
#include "game/deed.h"
#include "game/dialogue_table.h"
#include "game/effect.h"
#include "game/equip.h"
#include "game/item_charge.h"
#include "game/item_instance.h"
#include "game/item_ops.h"
#include "game/xp.h"

namespace effects_ops_detail {

CondId find_cond(const char* id) {
    for (std::size_t i = 0; i < kCondCount; ++i)
        if (std::strcmp(kCondIds[i], id) == 0) return static_cast<CondId>(i);
    return kNoCond;
}

DialogueId find_dialogue(const char* id) {
    for (std::size_t i = 0; i < kDialogueCount; ++i)
        if (std::strcmp(kDialogueIds[i], id) == 0) return static_cast<DialogueId>(i);
    return kNoDialogue;
}

PerkId find_perk(const char* id) {
    for (std::size_t i = 0; i < kPerkCount; ++i)
        if (std::strcmp(kPerkIds[i], id) == 0) return static_cast<PerkId>(i);
    return kNoPerk;
}

} // namespace effects_ops_detail

static void test_effects_context_gasmask() {
    using namespace effects_ops_detail;
    const EffectId sporeHaze = effect_by_string("spore_haze");
    const EffectId sporeCough = effect_by_string("spore_cough");
    const EffectId sporeExhaust = effect_by_string("spore_exhaust");
    const EffectId gasChoke = effect_by_string("gas_choke");
    const EffectId gasBlur = effect_by_string("gas_blur");
    const EffectId gasmaskSeal = effect_by_string("gasmask_seal");
    const ItemId gasmask = item_by_string("ip4_gasmask");
    const ItemId filter = item_by_string("gasmask_filter");
    CHECK(sporeHaze != kNoEffect && sporeCough != kNoEffect && sporeExhaust != kNoEffect);
    CHECK(gasChoke != kNoEffect && gasBlur != kNoEffect && gasmaskSeal != kNoEffect);
    CHECK(gasmask != kInvalidItem && filter != kInvalidItem);

    NpcPool pool;
    pool.init();
    Registry reg;
    std::uint64_t tick = 100u;
    std::uint32_t liveLayer = 0u;
    BodyView bv{};
    bv.reg = &reg;
    bv.pool = &pool;
    bv.tick = &tick;
    bv.liveLayer = &liveLayer;
    reg.ctx().emplace<const BodyView*>(&bv);

    const NpcId bareId = pool.spawn();
    const NpcId maskId = pool.spawn();
    pool.inventory(bareId).clear();
    pool.inventory(maskId).clear();
    pool.rpg(bareId) = fresh_rpg(1);
    pool.rpg(maskId) = fresh_rpg(1);
    const Entity bare = embody(reg, pool, bareId, 0);
    const Entity masked = embody(reg, pool, maskId, 0);
    CHECK(!reg.all_of<CameraTag>(bare) && !reg.all_of<CameraTag>(masked));

    CHECK(inventory_give(pool.inventory(maskId), gasmask, 1u) == 0u);
    CHECK(inventory_give(pool.inventory(maskId), filter, 1u) == 0u);
    Equipped& maskEq = reg.get_or_emplace<Equipped>(masked);
    CHECK(equip_item(pool.inventory(maskId), maskEq, 0u));

    for (const EffectId fx : {sporeHaze, sporeCough, sporeExhaust, gasChoke, gasBlur}) {
        CHECK(effect_apply(reg, bare, fx, tick));
        CHECK(effect_apply(reg, masked, fx, tick));
    }

    CHECK(effect_active(reg, bare, sporeHaze, tick));
    CHECK(!effect_mitigated(reg, bare, sporeHaze, tick));
    CHECK(std::fabs(effect_eval(reg, bare, sporeHaze, tick) - 0.65f) < 1e-5f);
    CHECK(std::fabs(body_quantity(reg, bare, Quantity::Speed, tick) - (0.65f * 0.60f)) < 1e-5f);
    CHECK(std::fabs(body_quantity(reg, bare, Quantity::Spread, tick) - (1.60f * 1.75f)) < 1e-5f);
    CHECK(std::fabs(body_quantity(reg, bare, Quantity::Upkeep, tick) - 1.45f) < 1e-5f);

    CHECK(!effect_active(reg, masked, sporeHaze, tick));
    CHECK(effect_mitigated(reg, masked, sporeHaze, tick));
    CHECK(effect_mitigated(reg, masked, gasChoke, tick));
    CHECK(std::fabs(effect_eval(reg, masked, sporeHaze, tick) - 1.0f) < 1e-5f);
    CHECK(std::fabs(body_quantity(reg, masked, Quantity::Speed, tick) - 1.0f) < 1e-5f);
    CHECK(std::fabs(body_quantity(reg, masked, Quantity::Spread, tick) - 1.0f) < 1e-5f);
    const float wantSeal = 1.0f / 1.12f;
    CHECK(std::fabs(body_quantity(reg, masked, Quantity::Upkeep, tick) - wantSeal) < 1e-5f);

    CHECK(unequip_slot(maskEq, EquipSlot::Tool));
    CHECK(effect_active(reg, masked, sporeHaze, tick));
    CHECK(!effect_mitigated(reg, masked, sporeHaze, tick));
    CHECK(std::fabs(body_quantity(reg, masked, Quantity::Speed, tick) - (0.65f * 0.60f)) < 1e-5f);

    CHECK(equip_item(pool.inventory(maskId), maskEq, 0u));
    pool.inventory(maskId).slots[0].charge = 0u;
    CHECK(slot_is_ruined(pool.inventory(maskId).slots[0]));
    CHECK(equipped_intact_index(pool.inventory(maskId), maskEq, EquipSlot::Tool) < 0);
    CHECK(effect_active(reg, masked, gasChoke, tick));
    CHECK(std::fabs(body_quantity(reg, masked, Quantity::Speed, tick) - (0.65f * 0.60f)) < 1e-5f);

    ItemOpCtx opCtx{};
    opCtx.reg = &reg;
    opCtx.pool = &pool;
    opCtx.actor = masked;
    opCtx.tick = tick;
    const ItemOpResult rech = item_op_recharge(opCtx, gasmask, filter, 1u, 45u);
    CHECK(rech.ok());
    CHECK(rech.chargeAfter == 45u);
    CHECK(!slot_is_ruined(pool.inventory(maskId).slots[0]));
    CHECK(effect_mitigated(reg, masked, gasChoke, tick));
    CHECK(std::fabs(body_quantity(reg, masked, Quantity::Speed, tick) - 1.0f) < 1e-5f);
    CHECK(std::fabs(body_quantity(reg, masked, Quantity::Upkeep, tick) - wantSeal) < 1e-5f);
}

static void test_effects_body_quantity_and_remove() {
    using namespace effects_ops_detail;
    const EffectId webRoot = effect_by_string("web_root");
    const EffectId web = effect_by_string("web");
    const EffectId stimRush = effect_by_string("stim_rush");
    const EffectId chemBrace = effect_by_string("chem_suit_brace");
    const PerkId fleet1 = find_perk("fleet_1");
    const ItemId liqArmor = item_by_string("armor_liquidator");
    CHECK(webRoot != kNoEffect && web != kNoEffect && stimRush != kNoEffect && chemBrace != kNoEffect);
    CHECK(fleet1 != kNoPerk && liqArmor != kInvalidItem);

    NpcPool pool;
    pool.init();
    Registry reg;
    std::uint64_t tick = 500u;
    BodyView bv{};
    bv.reg = &reg;
    bv.pool = &pool;
    bv.tick = &tick;
    reg.ctx().emplace<const BodyView*>(&bv);

    const NpcId nid = pool.spawn();
    pool.inventory(nid).clear();
    pool.rpg(nid) = fresh_rpg(1);
    const Entity body = embody(reg, pool, nid, 0);
    RpgStats& rs = reg.get<RpgStats>(body);
    rs.attr[static_cast<std::size_t>(Attr::Spd)] = 10u;
    rs.attr[static_cast<std::size_t>(Attr::Str)] = 16u;
    rs.perks[fleet1 >> 5] |= 1u << (fleet1 & 31u);

    CHECK(inventory_give(pool.inventory(nid), liqArmor, 1u) == 0u);
    Equipped& eq = reg.get_or_emplace<Equipped>(body);
    CHECK(equip_item(pool.inventory(nid), eq, 0u));
    CHECK(equipped_channel_resist(pool.inventory(nid), eq,
                                  static_cast<std::uint8_t>(DamageChannel::Chemistry)) == 75);

    const float wantForce = sheet_quantity(rs, Quantity::Force) * 1.15f;
    CHECK(std::fabs(body_quantity_total(reg, body, Quantity::Force, tick) - wantForce) < 1e-5f);

    CHECK(effect_apply(reg, body, webRoot, tick));
    CHECK(effect_apply(reg, body, web, tick));
    CHECK(effect_apply(reg, body, stimRush, tick));
    CHECK(locked_now<MoveLock>(reg, body, tick));
    CHECK(effect_remaining_ticks(reg, body, webRoot, tick) == kEffectTable[webRoot].durTicks);

    const float wantSpeedTotal =
        sheet_quantity(rs, Quantity::Speed) * 1.08f * 0.54f * 1.15f;
    CHECK(std::fabs(body_quantity_total(reg, body, Quantity::Speed, tick) - wantSpeedTotal) < 1e-4f);

    CHECK(effect_remove(reg, body, webRoot, tick));
    CHECK(!locked_now<MoveLock>(reg, body, tick));
    CHECK(effect_remaining_ticks(reg, body, webRoot, tick) == 0u);
    CHECK(!effect_remove(reg, body, webRoot, tick));

    const std::uint32_t cleared = effect_clear_quantity(reg, body, Quantity::Speed, tick, true);
    CHECK(cleared == 1u);
    CHECK(!effect_active(reg, body, web, tick));
    CHECK(effect_active(reg, body, stimRush, tick));
    const float afterClean = sheet_quantity(rs, Quantity::Speed) * 1.08f * 1.15f;
    CHECK(std::fabs(body_quantity_total(reg, body, Quantity::Speed, tick) - afterClean) < 1e-4f);
}

static void test_item_ops_grant_transform_recharge() {
    using namespace effects_ops_detail;
    const ItemId filterPack = item_by_string("stolen_filter_pack");
    const ItemId filter = item_by_string("gasmask_filter");
    const ItemId waterCoupon = item_by_string("water_coupon");
    const ItemId filteredWater = item_by_string("filtered_water");
    const ItemId sealedSample = item_by_string("blue_glow_sample_sealed");
    const ItemId openSample = item_by_string("blue_glow_sample_open");
    const ItemId gasmask = item_by_string("ip4_gasmask");
    const CondId wearingMask = find_cond("wearing_gasmask");
    CHECK(filterPack != kInvalidItem && filter != kInvalidItem);
    CHECK(waterCoupon != kInvalidItem && filteredWater != kInvalidItem);
    CHECK(sealedSample != kInvalidItem && openSample != kInvalidItem && gasmask != kInvalidItem);
    CHECK(wearingMask != kNoCond);

    NpcPool pool;
    pool.init();
    Registry reg;
    ItemInstances instances;
    EventBus bus;
    bus.init();
    std::uint64_t tick = 200u;
    BodyView bv{};
    bv.reg = &reg;
    bv.pool = &pool;
    bv.tick = &tick;
    reg.ctx().emplace<const BodyView*>(&bv);

    const NpcId nid = pool.spawn();
    pool.inventory(nid).clear();
    pool.rpg(nid) = fresh_rpg(1);
    const Entity actor = embody(reg, pool, nid, 0);

    ItemOpCtx ctx{};
    ctx.reg = &reg;
    ctx.pool = &pool;
    ctx.instances = &instances;
    ctx.bus = &bus;
    ctx.actor = actor;
    ctx.pos = vec3{10.0f, 10.0f, 2.0f};
    ctx.tick = tick;

    CHECK(inventory_give(pool.inventory(nid), filterPack, 1u) == 0u);
    const ItemOpResult unpack = item_op_grant(ctx, filterPack, filter, 3u, kNoCond, 5u);
    CHECK(unpack.ok());
    CHECK(unpack.quantity == 3u);
    CHECK(inventory_count_of_row(pool.inventory(nid), filterPack) == 0);
    CHECK(inventory_count_of_row(pool.inventory(nid), filter) == 3);
    CHECK(bus.size() == 3u);

    CHECK(inventory_give(pool.inventory(nid), waterCoupon, 1u) == 0u);
    const ItemOpResult gatedFail = item_op_grant(ctx, waterCoupon, filteredWater, 1u, wearingMask);
    CHECK(gatedFail.fail == ItemOpFail::ConditionFailed);
    CHECK(inventory_count_of_row(pool.inventory(nid), waterCoupon) == 1);

    const ObjectRef boundRef{ObjectKind::Item, 0, 0, 42u};
    const ItemId instSealed = item_born(instances, sealedSample, boundRef);
    CHECK(instSealed != kInvalidItem && item_inst(instSealed) != 0);
    CHECK(inventory_give(pool.inventory(nid), instSealed, 1u) == 0u);
    const ItemOpResult unseal = item_op_transform(ctx, instSealed, openSample, kNoCond, 4u);
    CHECK(unseal.ok());
    CHECK(item_row(unseal.produced) == item_row(openSample));
    CHECK(item_inst(unseal.produced) != 0);
    const ItemInstance* openedMeta = item_instance_of(instances, unseal.produced);
    CHECK(openedMeta != nullptr && openedMeta->bound.kind == boundRef.kind &&
          openedMeta->bound.id == boundRef.id);
    CHECK(inventory_count(pool.inventory(nid), instSealed) == 0);
    CHECK(inventory_count(pool.inventory(nid), unseal.produced) == 1);

    Inventory& inv = pool.inventory(nid);
    inv.clear();
    for (int i = 0; i < kInvSlots - 1; ++i) inv.slots[i] = ItemSlot{gasmask, 1u, kChargeNew};
    inv.slots[kInvSlots - 1] = ItemSlot{filterPack, 2u, kChargeNew};
    const ItemOpResult fullFail = item_op_grant(ctx, filterPack, filter, 3u);
    CHECK(fullFail.fail == ItemOpFail::NoSpace);
    CHECK(inv.slots[kInvSlots - 1].count == 2u);

    inv.clear();
    CHECK(inventory_give(inv, gasmask, 1u, 15u) == 0u);
    const ItemOpResult noFilter = item_op_recharge(ctx, gasmask, filter, 1u, 45u);
    CHECK(noFilter.fail == ItemOpFail::MissingReagent);
    CHECK(charge_of(inv.slots[0]) == 15u);

    CHECK(inventory_give(inv, filter, 2u) == 0u);
    const ItemOpResult r1 = item_op_recharge(ctx, gasmask, filter, 1u, 45u);
    CHECK(r1.ok() && r1.chargeAfter == 60u);
    CHECK(inventory_count_of_row(inv, filter) == 1);
    const ItemOpResult r2 = item_op_recharge(ctx, gasmask, filter, 1u, 90u);
    CHECK(r2.ok() && r2.chargeAfter == 90u);
    const ItemOpResult r3 = item_op_recharge(ctx, gasmask, filter, 1u, 10u);
    CHECK(r3.fail == ItemOpFail::AlreadyFull);
}

static void test_deeds_and_xp_pipeline() {
    const EffectId fieldInsight = effect_by_string("field_insight");
    CHECK(fieldInsight != kNoEffect);

    EventBus bus;
    bus.init();
    NpcPool pool;
    pool.init();
    Registry reg;
    const NpcId nid = pool.spawn();
    pool.rpg(nid) = fresh_rpg(1);
    const Entity actor = embody(reg, pool, nid, 0);

    deed_publish(bus, static_cast<VerbId>(kVerbCount), actor, kDeedNotPerson, vec3{}, 10u);
    deed_publish(bus, static_cast<VerbId>(kVerbCount), actor, kDeedNotPerson, vec3{}, 10u, 99u);
    CHECK(bus.size() == 0u);

    CHECK(deed_xp_from_value(0u) == 0u);
    CHECK(deed_xp_from_value(1u) == 1u);
    CHECK(deed_xp_from_value(50u) < deed_xp_from_value(500u));
    CHECK(deed_xp_from_value(1000000000u) == kDeedValuedXpCap);

    deed_publish_valued(bus, kVerbTrade, actor, kDeedNotPerson, vec3{4.0f, 4.0f, 2.0f}, 20u, 512u);
    CHECK(bus.size() == 1u);
    CHECK(deed_has_verb(bus.events()[0], kVerbTrade));
    const std::uint32_t expectedBase = deed_xp_from_value(512u);
    CHECK(bus.events()[0].d == expectedBase);

    const XpTick plain = deed_xp_step(reg, pool, bus);
    CHECK(plain.awarded == 1u && plain.xp == expectedBase);
    CHECK(reg.get<RpgStats>(actor).xp == expectedBase);

    bus.clear();
    CHECK(effect_apply(reg, actor, fieldInsight, 30u));
    deed_publish(bus, kVerbCraft, actor, kDeedNotPerson, vec3{4.0f, 4.0f, 2.0f}, 30u, 40u);
    CHECK(deed_xp_preview(reg, actor, 40u, 30u) == 50u);
    const XpTick boosted = deed_xp_step(reg, pool, bus);
    CHECK(boosted.awarded == 1u && boosted.xp == 50u);
    CHECK(reg.get<RpgStats>(actor).xp == expectedBase + 50u);
}

static void test_content_rows_integrity() {
    using namespace effects_ops_detail;
    const char* kNewConds[] = {
        "no_gasmask", "wearing_gasmask", "wearing_liquidator_armor", "no_chem_gear",
        "in_toxic_gas", "in_toxic_gas_unmasked", "in_smoke", "in_smoke_unmasked",
        "in_hermetic", "samosbor_active",
    };
    int badConds = 0;
    for (const char* cid : kNewConds) CHECK_LOOP(badConds, find_cond(cid) != kNoCond);
    CHECK(badConds == 0);

    const char* kNewEffects[] = {
        "spore_haze", "spore_cough", "spore_exhaust", "gas_choke", "gas_blur",
        "smoke_cough", "gasmask_seal", "chem_suit_brace", "antispore_clear",
        "stim_focus", "stim_rush", "adrenaline_melee", "field_insight",
    };
    int badEffects = 0;
    for (const char* eid : kNewEffects) CHECK_LOOP(badEffects, effect_by_string(eid) != kNoEffect);
    CHECK(badEffects == 0);

    const char* kVoicedNodes[] = {
        "q_wait", "q_done", "q_owed", "q_rest", "d_win", "d_lose",
        "samosbor_warn", "gasmask_ack",
    };
    int badVoices = 0;
    for (const char* nid : kVoicedNodes) {
        const DialogueId did = find_dialogue(nid);
        CHECK_LOOP(badVoices, did != kNoDialogue);
        if (did == kNoDialogue) continue;
        for (std::uint16_t f = 0; f < kSocietyCount; ++f) {
            const char* txt = dialogue_text(did, f);
            CHECK_LOOP(badVoices, txt != nullptr && txt[0] != '\0');
        }
    }
    CHECK(badVoices == 0);
}

static void test_effects_ops_all() {
    test_effects_context_gasmask();
    test_effects_body_quantity_and_remove();
    test_item_ops_grant_transform_recharge();
    test_deeds_and_xp_pipeline();
    test_content_rows_integrity();
}
