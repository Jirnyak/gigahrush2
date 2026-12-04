#include "game/conversation.h"

#include <cstdio>
#include <cstring>
#include <iterator>

#include "core/rng.h"
#include "game/desire.h"
#include "game/dice.h"
#include "game/embody.h"
#include "game/faction.h"
#include "game/needs.h"
#include "game/ranged_table.h"
#include "game/weapon_table.h"

namespace giga::game {

namespace {

using VisibleFn = bool (*)(const ConvContext&);
using LabelFn = const char* (*)(const ConvContext&);
using ActivateFn = ConvAction (*)(ConvContext&);

struct ConvOptionDef {
    const char* id;
    std::uint16_t order;
    LabelFn label;       // resolved per-context (quest marker)
    VisibleFn visible;   // nullptr = always
    ActivateFn activate;
};

const char* talk_label(const ConvContext&) { return "РАЗГОВОР"; }

ConvAction talk_activate(ConvContext& ctx) {
    ConvAction a;
    a.kind = ConvActionKind::Line;
    if (ctx.pool && ctx.speech && ctx.npc != kInvalidNpc) {
        a.line = speech_say(*ctx.speech, ctx.npc, SpeechSituation::Ambient,
                            ctx.pool->faction(ctx.npc), ctx.seed);
    }
    if (!a.line) a.line = "...";
    return a;
}

struct PartnerProbe {
    bool validAlive = false;
    Faction faction = Faction::Citizens;
    std::int16_t hp = 0;
    std::int16_t maxHp = 0;
    std::int16_t floor = kNoFloorLabel;
    Needs needs{};
    bool hasWeapon = false;
    std::int64_t cash = 0;
};

PartnerProbe probe_partner(const ConvContext& ctx) {
    PartnerProbe p;
    if (!ctx.pool || !ctx.pool->valid(ctx.npc) || !ctx.pool->alive(ctx.npc))
        return p;
    p.validAlive = true;
    const NpcPool& pool = *ctx.pool;
    p.faction = static_cast<Faction>(pool.faction(ctx.npc) % kFactionCount);
    p.hp = pool.hp(ctx.npc);
    p.maxHp = pool.max_hp(ctx.npc);
    p.floor = pool.floor(ctx.npc);
    p.needs = pool.needs(ctx.npc);

    const Inventory& inv = pool.inventory(ctx.npc);
    for (const ItemSlot& s : inv.slots) {
        if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item))
            continue;
        if (melee_for_item(s.item) != nullptr || ranged_for_item(s.item) != nullptr)
            p.hasWeapon = true;
    }
    p.cash = inventory_count(inv, kItemRuble);
    return p;
}

const char* faction_urgent_line(Faction f, Urgent u) {
    // Реплики авторские у пяти обществ; «Свои» говорят веткой по умолчанию —
    // жильцами (как их строка черт ИИ, [ai.h] kFactionTraits).
    const std::size_t fi = static_cast<std::size_t>(f) < kSocietyCount
                               ? static_cast<std::size_t>(f)
                               : static_cast<std::size_t>(Faction::Citizens);
    switch (u) {
        case Urgent::Wounded: {
            static constexpr const char* kLines[kSocietyCount] = {
                "Задело сильно, бинта в сумке нет. Если есть медицина — выручай.",
                "Ранен, перевязки нет. Принесёшь — сочтёмся.",
                "Плоть сечёт, а повязки нет. Подай — и дверь тебя запомнит.",
                "Кровопотеря, а медпакет пуст. Принесёшь — сочтёмся.",
                "Зацепило, перевязаться нечем. Неси, не тяни.",
            };
            return kLines[fi];
        }
        case Urgent::Thirsty: {
            static constexpr const char* kLines[kSocietyCount] = {
                "Вода на нуле, а краны сухие. Если есть бутылка — неси.",
                "Фляга сухая, смена длинная. Есть вода — выручай.",
                "Горло пересохло, воды нет. Поделишься флягой — зачтётся.",
                "Обезвоживание срывает работу. Принесёшь чистой воды — сочтёмся.",
                "Воды ни капли. Есть что пить — неси.",
            };
            return kLines[fi];
        }
        case Urgent::Hungry: {
            static constexpr const char* kLines[kSocietyCount] = {
                "Пайка кончилась, в сумке шаром покати. Подкинешь еды?",
                "Паёк вышел, а впереди сектор. Скинешь еды — выручишь.",
                "Живот пуст, а хлеба у нас не осталось. Принесёшь еды — отблагодарим.",
                "Голод портит расчёт, а провизии нет. Нужна еда.",
                "Жрать нечего. Есть паёк — неси, пока говорю спокойно.",
            };
            return kLines[fi];
        }
        case Urgent::NoAmmo: {
            static constexpr const char* kLines[kSocietyCount] = {
                "Оружие есть, а зарядить нечем. Попадутся патроны — неси.",
                "Ствол при мне, да патрон вышел. Найдёшь боеприпас под калибр — неси.",
                "Оружие без патронов молчит. Принесёшь патроны — пойдёт дело.",
                "Оружие разряжено — без патронов это труба. Добудешь боекомплект?",
                "Ствол сухой, маслин нет. Есть патроны — неси, разговор короткий.",
            };
            return kLines[fi];
        }
        case Urgent::Broken: {
            static constexpr const char* kLines[kSocietyCount] = {
                "Вещи изношены вхлам, до верстака не дошёл. Нужна замена.",
                "Снаряжение битое, держится на честном слове. Нужна замена.",
                "Вещь износилась, трещит по швам. Нужен целый инструмент.",
                "Инструмент изношен сверх допуска. Принесёшь замену — возьму.",
                "Снаряга в труху. Есть что посвежее — неси.",
            };
            return kLines[fi];
        }
        default:
            return nullptr;
    }
}

DesireCtx desire_ctx(const ConvContext& ctx) {
    DesireCtx d;
    d.reg = ctx.reg;
    d.pool = ctx.pool;
    d.desires = ctx.desires;
    d.bus = ctx.bus;
    d.executor = ctx.player;
    d.customer = ctx.npc;
    d.tick = ctx.tick;
    return d;
}

const char* desire_line(const ConvContext& ctx, Faction f, const DesireTalk& t) {
    if (ctx.line == nullptr || ctx.lineCap == 0) return nullptr;
    const char* item = item_valid(t.target) ? item_name(t.target) : "";
    const unsigned n = t.amount;
    switch (t.outcome) {
        case DesireOutcome::Asked: {
            const char* voice = faction_urgent_line(f, t.need);
            std::snprintf(ctx.line, ctx.lineCap, "%s Нужно: %s ×%u.", voice ? voice : "", item, n);
            return ctx.line;
        }
        case DesireOutcome::Waiting:
            std::snprintf(ctx.line, ctx.lineCap, "Жду: %s ×%u.", item, n);
            return ctx.line;
        case DesireOutcome::Resting:
            std::snprintf(ctx.line, ctx.lineCap, "Выручил уже — пока ничего не нужно.");
            return ctx.line;
        case DesireOutcome::Done:
            std::snprintf(ctx.line, ctx.lineCap,
                          "Выручил — %s ×%u. Должен тебе %u ₽ — выбирай в торге.", item, n,
                          static_cast<unsigned>(t.debt));
            return ctx.line;
        case DesireOutcome::Owed:
            std::snprintf(ctx.line, ctx.lineCap, "Должен тебе %u ₽ — выбирай в торге.",
                          static_cast<unsigned>(t.debt));
            return ctx.line;
        case DesireOutcome::NotGiven:
            std::snprintf(ctx.line, ctx.lineCap,
                          "Не передать: %s на тебе, или мне некуда взять.", item);
            return ctx.line;
        case DesireOutcome::Silent:
        case DesireOutcome::NoNeed:
            break;
    }
    return nullptr;
}

const char* quest_label(const ConvContext& ctx) {
    return desire_marked(desire_ctx(ctx)) ? "ЗАДАНИЕ !" : "ЗАДАНИЕ";
}

ConvAction quest_activate(ConvContext& ctx) {
    ConvAction a;
    a.kind = ConvActionKind::Line;

    const PartnerProbe p = probe_partner(ctx);
    if (!p.validAlive) {
        a.line = "Ответа нет.";
        return a;
    }

    if (ctx.line != nullptr && ctx.lineCap != 0)
        if (const char* said = desire_line(ctx, p.faction, desire_talk(desire_ctx(ctx)))) {
            a.line = said;
            return a;
        }

    if (ctx.speech && ctx.reg && ctx.npcBody != entt::null &&
        ctx.reg->valid(ctx.npcBody)) {
        const SpeechContext sc =
            speech_context(*ctx.reg, *ctx.pool, ctx.npc, 0);
        const SpeechSituation sit = speech_situation(sc);
        if (sit == SpeechSituation::Combat || sit == SpeechSituation::Fear) {
            if (const char* bark =
                    speech_say(*ctx.speech, ctx.npc, sit,
                               static_cast<std::uint16_t>(p.faction), ctx.seed)) {
                a.line = bark;
                return a;
            }
        }
    }

    if (p.needs.seeded != 0 && p.needs.sleep <= kSleepWarnAt) {
        a.line = "С ног валюсь — сейчас не до подрядов, до койки бы добраться.";
        return a;
    }

    const bool deepFloor = (p.floor != kNoFloorLabel) &&
                           (p.floor <= -14 || p.floor >= 14);
    const std::uint32_t roll = hash2(ctx.npc, ctx.seed);

    switch (p.faction) {
        case Faction::Liquidators:
            if (!p.hasWeapon)
                a.line = "Ствола в сумке нет — без оружия в сектор не сунешься. Есть чем вооружиться — неси в торг.";
            else if (deepFloor)
                a.line = "Сектор на глубине тяжёлый, лишних рук в наряд нет. Держи фильтр при себе и проверяй герму.";
            else if ((roll & 1u) == 0u)
                a.line = "Обход закрыт дежурной сменой, сторонних нарядов нет.";
            else
                a.line = "Лишней работы по линии нет — патроны и аптечки при себе держи.";
            return a;
        case Faction::Scientists:
            if (deepFloor)
                a.line = "На этой отметке замеры идут без перерыва. Подрядов нет, но приборы и расходники берём через торг.";
            else if (p.cash == 0)
                a.line = "Бюджета на подряд нет — карман пуст. Только прямой обмен по торгу.";
            else
                a.line = "Внештатных заявок нет — все пробы закрываем силами лаборатории.";
            return a;
        case Faction::Cultists:
            if (deepFloor)
                a.line = "В глубине трубы поют громче. Поручений чужим нет — кто держит дверь, тот и свой.";
            else
                a.line = "Отдельного послушания сейчас нет. Оставь хлеб у батареи или загляни в торг.";
            return a;
        case Faction::Wild:
            if (!p.hasWeapon)
                a.line = "В руках пусто, работы не дам. Есть ствол или нож на обмен — открывай торг.";
            else if (p.cash == 0)
                a.line = "Платить мне нечем, наёмников не беру. Только натуральный обмен.";
            else
                a.line = "Своих дел хватает, чужих в долю не берём. Есть товар — показывай в торге.";
            return a;
        case Faction::Citizens:
        default:
            if (deepFloor)
                a.line = "На такой глубине поручений нет — каждый сам добирается до гермы.";
            else if (p.cash == 0)
                a.line = "Работы за плату нет — сам на нуле, разве что обмен по бартеру.";
            else
                a.line = "Лишней работы сейчас нет — проверь торг или поспрашивай по этажу.";
            return a;
    }
}

const char* trade_label(const ConvContext&) { return "ТОРГ"; }

ConvAction trade_activate(ConvContext&) {
    ConvAction a;
    a.kind = ConvActionKind::Barter;
    return a;
}

const char* teller_label(const ConvContext&) { return "КАССА"; }

ConvAction teller_activate(ConvContext&) {
    ConvAction a;
    a.kind = ConvActionKind::Teller;
    return a;
}

bool dice_visible(const ConvContext& ctx) {
    return conv_party_holds(ctx, kItemDiceBone);
}

const char* dice_label(const ConvContext&) { return "КОСТИ"; }

ConvAction dice_activate(ConvContext& ctx) {
    ConvAction a;
    if (!ctx.pool || !ctx.reg) return a;
    const std::int32_t stake = dice_stake_for(*ctx.pool, ctx.npc);
    if (stake <= 0) {
        a.kind = ConvActionKind::Line;
        a.line = "Ставить ему нечего — карман пуст.";
        return a;
    }
    NpcId playerId = kInvalidNpc;
    if (const auto* nr = ctx.reg->try_get<NpcRef>(ctx.player))
        if (ctx.pool->valid(nr->id)) playerId = nr->id;
    if (playerId == kInvalidNpc) return a;
    if (inventory_count(ctx.pool->inventory(playerId), kItemRuble) < stake) {
        a.kind = ConvActionKind::Line;
        a.line = "Тебе нечем крыть его ставку.";
        return a;
    }
    a.kind = ConvActionKind::Dice;
    return a;
}

const char* leave_label(const ConvContext&) { return "УЙТИ"; }

ConvAction leave_activate(ConvContext&) {
    ConvAction a;
    a.kind = ConvActionKind::Close;
    return a;
}

constexpr ConvOptionDef kConvOptions[] = {
    {"talk", 0, talk_label, nullptr, talk_activate},
    {"quest", 10, quest_label, nullptr, quest_activate},
    {"trade", 20, trade_label, nullptr, trade_activate},
    {"teller", 30, teller_label, nullptr, teller_activate},
    // The games band starts at 100, per the reference's spacing: dice first,
    // durak/domino/checkers land as siblings without renumbering anything.
    {"dice", 100, dice_label, dice_visible, dice_activate},
    {"leave", 9000, leave_label, nullptr, leave_activate},
};

constexpr bool conv_options_sorted() {
    for (std::size_t i = 1; i < std::size(kConvOptions); ++i)
        if (kConvOptions[i - 1].order > kConvOptions[i].order) return false;
    return true;
}
static_assert(conv_options_sorted(),
              "keep kConvOptions sorted by order; the projection relies on it");
// Таблица обязана уехать в меню ЦЕЛИКОМ: кап — это запас, а не отбор.
static_assert(std::size(kConvOptions) <= kConvMaxOptions,
              "kConvMaxOptions must cover the whole table");

bool option_visible(const ConvOptionDef& def, const ConvContext& ctx) {
    return def.visible == nullptr || def.visible(ctx);
}

} // namespace

std::size_t conv_options(const ConvContext& ctx, ConvOption* out,
                         std::size_t cap) {
    // The table is authored in (order, id) order — asserted, not sorted at
    // runtime, so the projection is a filtered copy and nothing allocates.
    std::size_t n = 0;
    for (const ConvOptionDef& def : kConvOptions) {
        if (!option_visible(def, ctx)) continue;
        if (n >= cap) break;
        out[n].id = def.id;
        out[n].label = def.label(ctx);
        out[n].order = def.order;
        ++n;
    }
    return n;
}

ConvAction conv_activate(ConvContext& ctx, const char* id) {
    if (!id) return {};
    for (const ConvOptionDef& def : kConvOptions) {
        if (std::strcmp(def.id, id) != 0) continue;
        // The menu the player saw is the contract: an option that is not
        // visible right now must not act, however it was asked for.
        if (!option_visible(def, ctx)) return {};
        return def.activate(ctx);
    }
    return {};
}

bool conv_party_holds(const ConvContext& ctx, ItemId item) {
    if (!ctx.pool || ctx.npc == kInvalidNpc || !item_valid(item)) return false;
    auto holds = [item](const Inventory& inv) {
        for (const ItemSlot& s : inv.slots)
            if (s.item == item && s.count > 0) return true;
        return false;
    };
    if (holds(ctx.pool->inventory(ctx.npc))) return true;
    // The player's bag is a pool row too ([npcs.md] — the player is a record).
    if (ctx.reg && ctx.reg->valid(ctx.player)) {
        if (const auto* nr = ctx.reg->try_get<NpcRef>(ctx.player)) {
            if (ctx.pool->valid(nr->id) && holds(ctx.pool->inventory(nr->id)))
                return true;
        }
    }
    return false;
}

} // namespace giga::game
