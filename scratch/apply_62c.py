import csv
from pathlib import Path

ROOT = Path("c:/gigahrush2")

def read_csv_rows(path):
    with open(path, encoding="utf-8", newline="") as f:
        r = csv.reader(f)
        header = next(r)
        rows = list(r)
    return header, rows

def write_csv_rows(path, header, rows):
    with open(path, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(header)
        w.writerows(rows)

def read_tsv_rows(path):
    with open(path, encoding="utf-8", newline="") as f:
        r = csv.reader(f, delimiter="\t")
        header = next(r)
        rows = list(r)
    return header, rows

def write_tsv_rows(path, header, rows):
    with open(path, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, delimiter="\t", lineterminator="\n")
        w.writerow(header)
        w.writerows(rows)

# 1. data/conditions.csv
new_conds = [
    ["has_flashlight", "bag:self:flashlight:1", "в сумке есть фонарик"],
    ["has_duct_tape_2", "bag:self:duct_tape:2", "в сумке не меньше двух мотков изоленты"],
    ["has_cleaning_kit", "bag:self:cleaning_kit:1", "в сумке есть чистящий комплект"],
    ["has_blueprint_t1", "bag:self:blueprint_t1_folder:1", "в сумке есть папка чертежей базового ремонта"],
    ["has_ammo_coupon_9mm", "bag:self:ammo_coupon_9mm:1", "в сумке есть патронный корешок на девять миллиметров"],
    ["has_homemade_ammo_manual", "bag:self:homemade_ammo_instruction:1", "в сумке есть инструкция кустарных патронов"],
]
c_hdr, c_rows = read_csv_rows(ROOT / "data/conditions.csv")
existing_cond_ids = {r[0] for r in c_rows}
for r in new_conds:
    if r[0] not in existing_cond_ids:
        c_rows.append(r)
write_csv_rows(ROOT / "data/conditions.csv", c_hdr, c_rows)

# 2. data/quests.csv + assets/lore/quests_en.csv
new_quests_ru = [
    ["khrushi_duct_patch", "stock", "has_duct_tape_2", "35", "45",
     "в прихожей оторвало уплотнитель от рамы, а скрутка на времянке искрит; выручат два мотка синей изоленты с полок или из кладовой"],
    ["khrushi_caustic_clean", "stock", "has_cleaning_kit", "45", "75",
     "после ночной протечки на пороге въелась липкая дрянь и сажа; нужен целый чистящий комплект со щёткой и содой"],
    ["khrushi_stair_light", "stock", "has_flashlight", "50", "90",
     "сосед уронил свой фонарь в тёмную шахту и боится спускаться за водой; отдаст по долгу за целый рабочий фонарик"],
    ["khrushi_bench_schemes", "stock", "has_blueprint_t1", "55", "95",
     "слесарь во дворе собирает замок на тамбур и путает допуски; ему нужна папка бытовых чертежей из шкафов жилого этажа или архива"],
    ["depot_ammo_coupon", "stock", "has_ammo_coupon_9mm", "60", "110",
     "у сторожевого поста лежит пустой Макаров без боезапаса; с казённым патронным листком на девятку сменщик сможет взять коробку со склада"],
    ["bazaar_ammo_manual", "stock", "has_homemade_ammo_manual", "75", "140",
     "мастер у токарного станка готов давить патроны для обходов, но забыл навеску пороха; нужна книжка с кустарными схемами"],
]
new_quests_en = [
    ["khrushi_duct_patch", "stock", "has_duct_tape_2", "35", "45",
     "the hallway weatherstrip tore loose and the splice keeps sparking; two rolls of electrical tape from a pantry or shelf will hold it"],
    ["khrushi_caustic_clean", "stock", "has_cleaning_kit", "45", "75",
     "last night's leak left slick soot and sludge across the threshold; a full cleaning kit with brass brush and soda will scrub it down"],
    ["khrushi_stair_light", "stock", "has_flashlight", "50", "90",
     "a neighbor dropped his lamp down the dark shaft and won't go for water blind; he will pay over price for one working flashlight"],
    ["khrushi_bench_schemes", "stock", "has_blueprint_t1", "55", "95",
     "the courtyard fitter is rebuilding an airlock latch by feel and keeps missing tolerances; bring him a household repair dossier from residential closets or the archive"],
    ["depot_ammo_coupon", "stock", "has_ammo_coupon_9mm", "60", "110",
     "the watchman's Makarov sits empty on the desk; an official 9mm ammo coupon lets him draw fresh rounds from stores"],
    ["bazaar_ammo_manual", "stock", "has_homemade_ammo_manual", "75", "140",
     "a lathe hand wants to press pistol and buckshot shells for patrols but lacks the powder charges; bring him a manual on homemade ammunition"],
]
q_hdr, q_rows = read_csv_rows(ROOT / "data/quests.csv")
qe_hdr, qe_rows = read_csv_rows(ROOT / "assets/lore/quests_en.csv")
existing_q_ids = {r[0] for r in q_rows}
for ru, en in zip(new_quests_ru, new_quests_en):
    if ru[0] not in existing_q_ids:
        q_rows.append(ru)
        qe_rows.append(en)
write_csv_rows(ROOT / "data/quests.csv", q_hdr, q_rows)
write_csv_rows(ROOT / "assets/lore/quests_en.csv", qe_hdr, qe_rows)

# 3. data/dialogue_nodes.csv + assets/lore/dialogue_nodes_en.csv
new_nodes = [
    # lore_first_hour (no digits, <= 240B UTF-8, clean voice variety)
    ("lore_first_hour", "",
     "Сначала бери лом и еду во дворе, потом смотри цветные трубы у лифтов. Без света, бинта и воды в низкие шахты не лезь.",
     "Grab a crowbar and rations in the courtyard first, then read the painted pipes by the lifts. Never drop into dark shafts without light, bandages, and water."),
    ("lore_first_hour", "citizens",
     "Пошарь в ящиках во дворе и подвале, да поспрашивай соседей, кому чего не хватает. По мелочи соберёшься и не пропадёшь.",
     "Check the courtyard and basement crates, then ask neighbors what they are short on. You will piece together a kit quick enough."),
    ("lore_first_hour", "liquidators",
     "Забери инструмент, проверь пломбы и изучи доску у лифта до выхода. По шуму стволов лишний раз не лезь, пока без брони.",
     "Draw a heavy tool, check your seals, and read the noticeboard by the lift before stepping out. Stay clear of gunfire while you have no armor."),
    ("lore_first_hour", "cultists",
     "Слушай стену перед шагом и держи под рукой лом. Свежая штукатурка прячет чужое добро, а спешка приводит к беде.",
     "Listen to the concrete before you step and keep iron in hand. Fresh plaster hides old stashes, while haste brings trouble."),
    ("lore_first_hour", "scientists",
     "Обшарьте кладовые жилого яруса, отметьте ближайшую гермодверь и соберите пару перевязок. Вылазку без плана тут редко прощают.",
     "Clear the living-tier closets, mark the nearest blast door, and pack two dressings. Unplanned sorties rarely end well here."),
    ("lore_first_hour", "wild",
     "Лом в руки, глаза на свежую штукатурку в стенах. Вскроешь пару ниш, скинешь лишнее на обмене, тогда и ствол потянешь.",
     "Crowbar in hand, eyes on fresh plaster patches. Crack two hidden niches, flip what you don't need, and you will afford real iron soon enough."),

    # lore_desire_barter
    ("lore_desire_barter", "",
     "Выручишь человека с водой, бинтом или нужной деталью, он запишет долг за собой. Потом заберёшь вещь с его полки без рублей.",
     "Help someone out with water, a bandage, or a spare part and they put credit on their tab. Next minute you pull real gear off their shelf without cash."),
    ("lore_desire_barter", "citizens",
     "Наличные тут мало кого греют. Принесёшь соседу то, что он просил, сразу отдаст из заначки сверх цены.",
     "Paper money barely buys salt here. Bring a neighbor what they asked for and they pay over the odds from their private stash."),
    ("lore_desire_barter", "liquidators",
     "Закроешь заявку по снабжению, и старшина откроет ящик со склада на сумму долга. Просто так казённое не выдают.",
     "Fill a supply request and the quartermaster opens the locker up to what he owes you. Nothing leaves stores for a pretty smile."),
    ("lore_desire_barter", "cultists",
     "Дар за труд надёжнее монеты. Когда сам закрыл чужую нужду, человек откроет сумку без лишнего торга.",
     "A favor repaid holds truer than coin. Fill another's need first and their pack opens without haggling."),
    ("lore_desire_barter", "scientists",
     "Бартер идёт по твёрдой оценке: выполнили заявку на реагент или деталь, и разницу сразу забираете со склада приборами.",
     "Barter runs on a strict ledger: deliver the requested part or reagent and draw the balance from our cabinet in tools."),
    ("lore_desire_barter", "wild",
     "Не трать время на пустой трёп. Гляди, что горит у человека, тащи заказ и выгребай у него патроны и медицину по расчёту.",
     "Skip the small talk. See what a guy is hurting for, haul it back, and clean out his ammo and medkit slot against the debt."),

    # lore_first_gun
    ("lore_first_gun", "",
     "Начинай с лома или топора, чтобы не греметь на весь пролёт. Макаров и патроны чаще всего лежат в депо, метро и оружейных шкафах.",
     "Start with a crowbar or axe so you don't wake the whole hall. Makarovs and 9mm boxes turn up most often in the Depot, Metro, and security lockers."),
    ("lore_first_gun", "citizens",
     "У нас в жилом блоке редко у кого пистолет водится. Ребята спускаются в депо или копят патронные корешки на обмен.",
     "Hardly anyone keeps a pistol on the living floors. Folks head down to the Depot or save ammo slips to trade."),
    ("lore_first_gun", "liquidators",
     "Без патронного талона оружейку не откроют, но в старом метро и депо посты брошены. Ищи там пистолет или помповик, а выстрел береги.",
     "No armory opens without an ammo slip, though Depot and Metro posts sit abandoned. Check there for a pistol or pump gun, and mind your noise."),
    ("lore_first_gun", "cultists",
     "Железо без пороха молчит тихо, а выстрел сзывает всех голодных с лестницы. Найдёшь пистолет, носи в кобуре до последнего.",
     "Cold iron keeps silent while a gunshot calls every hungry thing on the stairs. Find a sidearm and keep it holstered until you have no choice."),
    ("lore_first_gun", "scientists",
     "Достанете книжку по сборке патронов, и на токарном станке сами накатаете боезапас. Для начала хватает пистолета и крепкого лома.",
     "Recover a manual on homemade ammunition and you can press rounds yourself on a lathe. Early on, a sidearm and heavy crowbar cover most threats."),
    ("lore_first_gun", "wild",
     "Глупо лезть за автоматом в первую смену. Возьми девятку с корешком, крутани гильзы на токарке или выменяй дробовик на Базаре.",
     "Chasing a rifle on shift one gets you killed. Grab a nine-mil with an issue slip, spin shells on a lathe, or trade for a shotgun at the Market."),
]

dn_hdr, dn_rows = read_csv_rows(ROOT / "data/dialogue_nodes.csv")
dne_hdr, dne_rows = read_csv_rows(ROOT / "assets/lore/dialogue_nodes_en.csv")
existing_node_keys = {(r[0], r[1]) for r in dn_rows}

for nid, voice, ru, en in new_nodes:
    b = len(ru.encode("utf-8"))
    if b > 240:
        raise SystemExit(f"UTF-8 > 240B: {nid} {voice}: {b}")
    if (nid, voice) not in existing_node_keys:
        idx = str(len(dn_rows))
        dn_rows.append([nid, voice, "text", "", ru, ""])
        dne_rows.append([idx, nid, voice, en])

write_csv_rows(ROOT / "data/dialogue_nodes.csv", dn_hdr, dn_rows)
write_csv_rows(ROOT / "assets/lore/dialogue_nodes_en.csv", dne_hdr, dne_rows)

# 4. data/dialogue_answers.csv + assets/lore/dialogue_answers_en.csv
da_hdr, da_rows = read_csv_rows(ROOT / "data/dialogue_answers.csv")
dae_hdr, dae_rows = read_csv_rows(ROOT / "assets/lore/dialogue_answers_en.csv")
assert len(da_rows) == len(dae_rows), (len(da_rows), len(dae_rows))

# Build paired list so insertions stay strictly 1:1
paired = []
for ru_r, en_r in zip(da_rows, dae_rows):
    assert ru_r[0] == en_r[1], (ru_r, en_r)
    paired.append([ru_r[:], en_r[:]])

# Unlock smart_2 on lore_craft_benches
for ru_r, en_r in paired:
    if ru_r[0] == "ask_survival" and ru_r[6] == "lore_craft_benches":
        ru_r[2] = ""  # remove smart_2 gate so Intelligence-1 rookies can find benches

existing_ans_keys = {(ru_r[0], ru_r[6]) for ru_r, _ in paired}

def insert_before_back(node_id, back_next, ru_row, en_text):
    if (ru_row[0], ru_row[6]) in existing_ans_keys:
        return
    for i, (r, _) in enumerate(paired):
        if r[0] == node_id and r[6] == back_next and not r[2]:
            paired.insert(i, [ru_row, ["0", node_id, en_text]])
            existing_ans_keys.add((ru_row[0], ru_row[6]))
            return
    raise SystemExit(f"Could not find back row for {node_id} -> {back_next}")

insert_before_back(
    "ask_survival", "ask_block",
    ["ask_survival", "С чего тут начать, чтобы до завтра дожить?", "", "", "", "", "lore_first_hour", "совет новичку на первый час в Хрущах"],
    "Where do I start just to make it through the day?"
)
insert_before_back(
    "ask_survival", "ask_block",
    ["ask_survival", "Как тут работают дела и обмен без рублей?", "", "", "", "", "lore_desire_barter", "как поручения дают долг в обмене"],
    "How do favors and barter work here without cash?"
)
insert_before_back(
    "ask_gear_tips", "ask_block",
    ["ask_gear_tips", "Где разжиться первым стволом и патронами?", "", "", "", "", "lore_first_gun", "поиск первого оружия и патронов к нему"],
    "Where can I scrape up my first gun and rounds?"
)

new_da_rows = []
new_dae_rows = []
for idx, (ru_r, en_r) in enumerate(paired):
    en_r[0] = str(idx)
    en_r[1] = ru_r[0]
    new_da_rows.append(ru_r)
    new_dae_rows.append(en_r)

write_csv_rows(ROOT / "data/dialogue_answers.csv", da_hdr, new_da_rows)
write_csv_rows(ROOT / "assets/lore/dialogue_answers_en.csv", dae_hdr, new_dae_rows)

# 5. assets/lore/bloknet_board.tsv + assets/lore/bloknet_board_en.tsv
bn_hdr, bn_rows = read_tsv_rows(ROOT / "assets/lore/bloknet_board.tsv")
bne_hdr, bne_rows = read_tsv_rows(ROOT / "assets/lore/bloknet_board_en.tsv")
assert len(bn_rows) == len(bne_rows)
existing_tids = {r[1] for r in bn_rows}

new_board = [
    (
        ["/zhek/", "9000", "0", "ЭТ-06", "Старожил двора",
         "Первый час в Хрущах: где брать станки, первый ствол и куда спускаться дальше",
         "Для тех, кто только вышел к лифту с пустыми карманами.\n1. Во дворе рядом с доской стоят ящик запаса, верстак и токарный станок. Битое железо разбирайте на верстаке в детали, а лом берите в руки сразу: он вскрывает свежую штукатурку в стенах без лишнего шума.\n2. На первом выходе не ищите автомат: держите лом или газовый ключ, соберите казённые патронные листки на девятку и пошарьте оружейные шкафы в подземном Депо и старом Метро — там лежат Макаровы и помповый ЧИЖ.\n3. Когда попадётся книжка про кустарные патроны и папка бытовых чертежей, накатаете девятку и дробь сами на токарке."],
        ["/zhek/", "9000", "0", "FL-06", "Courtyard Old-Timer",
         "First hour in Khrushchy: benches, your first gun, and where to head next",
         "For anyone stepping off the lift empty-handed.\n1. By the courtyard board you already have a reserve crate, a workbench, and a lathe. Break bent scrap down into parts at the bench, and keep a crowbar in hand: it opens fresh plaster stashes quietly.\n2. Skip chasing rifles on day one: carry a crowbar or pipe wrench, collect 9mm issue coupons, and check security lockers in the underground Depot and old Metro for Makarovs and CHIZH pump shotguns.\n3. Once you find a homemade ammo manual and basic repair blueprints, you can press rounds yourself on a lathe."]
    ),
    (
        ["/trd/", "9001", "9000", "ЭТ-06", "Меняла двора", "",
         ">>9000\nИ не торопитесь тратить редкие рубли на барыгу. Поспрашивайте соседей у лифта, что у них горит прямо сейчас: за пару мотков изоленты, чистящий комплект, фонарик или папку чертежей человек запишет за собой долг, и вы заберёте с его полки патроны, аптечку или фильтр без копейки наличных."],
        ["/trd/", "9001", "9000", "FL-06", "Courtyard Trader", "",
         ">>9000\nAnd don't burn scarce rubles at the first stall. Ask neighbors by the lift what they need right now: bring two rolls of electrical tape, a cleaning kit, a flashlight, or a repair dossier and they put the debt on their tab so you can pull ammo, a medkit, or a filter off their shelf cash-free."]
    ),
    (
        ["/liq/", "9002", "9000", "ЭТ-06", "Старший обхода", "",
         ">>9000\nМаршрут по ярусам держите по силам. Сначала обживите Хрущи и Падик, сходите в Котельную, Спецархив и Депо за бумагой, одеждой и первым стволом. Потом уже поднимайтесь на Базар и в Оранжерею или спускайтесь в Метро. В Санчасть, Подстанцию, Виварий, Криосвод и к нижнему Реактору без противогаза ИП-4, сменного угля, геля от ожогов и стабилизаторов ПСИ не суйтесь — скрутит на первом же пролёте."],
        ["/liq/", "9002", "9000", "FL-06", "Patrol Lead", "",
         ">>9000\nKeep your descent pacing sane. Gear up in Khrushchy and the Entryway first, then run Boiler, Archive, and Depot for schematics, clothes, and a sidearm. After that hit the Market and Hydroponics or drop to Metro. Stay out of Infirmary, Substation, Clinic Lab, Cryo Vault, and the deep Reactor until you wear an IP-4 mask with spare filters, burn gel, and PSI stabilizers."]
    ),
]
for ru, en in new_board:
    if ru[1] not in existing_tids:
        bn_rows.append(ru)
        bne_rows.append(en)
write_tsv_rows(ROOT / "assets/lore/bloknet_board.tsv", bn_hdr, bn_rows)
write_tsv_rows(ROOT / "assets/lore/bloknet_board_en.tsv", bne_hdr, bne_rows)

print("APPLIED 62C:",
      "conds=", len(c_rows),
      "quests=", len(q_rows),
      "nodes=", len(dn_rows),
      "answers=", len(new_da_rows),
      "bloknet=", len(bn_rows))
