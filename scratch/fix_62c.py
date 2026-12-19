import csv
from pathlib import Path

ROOT = Path("c:/gigahrush2")

# 1. Fix voice rows in data/dialogue_nodes.csv: voice rows must have show=""
with open(ROOT / "data/dialogue_nodes.csv", encoding="utf-8", newline="") as f:
    r = csv.reader(f)
    hdr = next(r)
    rows = list(r)

fixed = 0
for row in rows:
    if row[1] and row[2]:
        row[2] = ""
        fixed += 1

with open(ROOT / "data/dialogue_nodes.csv", "w", encoding="utf-8", newline="") as f:
    w = csv.writer(f, lineterminator="\n")
    w.writerow(hdr)
    w.writerows(rows)

# 2. Rewrite bloknet_board.tsv and bloknet_board_en.tsv tail (ids 9000..9002) with proper literal \n TSV formatting
def fix_bloknet_tsv(path, replacements):
    lines = path.read_text(encoding="utf-8").splitlines()
    # Keep everything up to thread 8999 (parent_id=8998, line index 233)
    kept = []
    for line in lines:
        cols = line.split("\t")
        if len(cols) == 7 and cols[1] in ("9000", "9001", "9002"):
            continue
        # Also skip multi-line leftovers starting after 8999
        if line.startswith(('1. ', '2. ', '3. ', 'И не торопитесь', 'Маршрут по ярусам', "And don't burn", 'Keep your descent')):
            continue
        kept.append(line)
    for row in replacements:
        kept.append("\t".join(row))
    path.write_text("\n".join(kept) + "\n", encoding="utf-8")

fix_bloknet_tsv(ROOT / "assets/lore/bloknet_board.tsv", [
    ["/zhek/", "9000", "0", "ЭТ-06", "Старожил двора",
     "Первый час в Хрущах: где брать станки, первый ствол и куда спускаться дальше",
     "Для тех, кто только вышел к лифту с пустыми карманами.\\n1. Во дворе рядом с доской стоят ящик запаса, верстак и токарный станок. Битое железо разбирайте на верстаке в детали, а лом берите в руки сразу: он вскрывает свежую штукатурку в стенах без лишнего шума.\\n2. На первом выходе не ищите автомат: держите лом или газовый ключ, соберите казённые патронные листки на девятку и пошарьте оружейные шкафы в подземном Депо и старом Метро — там лежат Макаровы и помповый ЧИЖ.\\n3. Когда попадётся книжка про кустарные патроны и папка бытовых чертежей, накатаете девятку и дробь сами на токарке."],
    ["/trd/", "9001", "9000", "ЭТ-06", "Меняла двора", "",
     ">>9000\\nИ не торопитесь тратить редкие рубли на барыгу. Поспрашивайте соседей у лифта, что у них горит прямо сейчас: за пару мотков изоленты, чистящий комплект, фонарик или папку чертежей человек запишет за собой долг, и вы заберёте с его полки патроны, аптечку или фильтр без копейки наличных."],
    ["/liq/", "9002", "9000", "ЭТ-06", "Старший обхода", "",
     ">>9000\\nМаршрут по ярусам держите по силам. Сначала обживите Хрущи и Падик, сходите в Котельную, Спецархив и Депо за бумагой, одеждой и первым стволом. Потом уже поднимайтесь на Базар и в Оранжерею или спускайтесь в Метро. В Санчасть, Подстанцию, Виварий, Криосвод и к нижнему Реактору без противогаза ИП-4, сменного угля, геля от ожогов и стабилизаторов ПСИ не суйтесь — скрутит на первом же пролёте."],
])

fix_bloknet_tsv(ROOT / "assets/lore/bloknet_board_en.tsv", [
    ["/zhek/", "9000", "0", "FL-06", "Courtyard Old-Timer",
     "First hour in the Flats: benches, your first gun, and where to head next",
     "For anyone stepping off the lift empty-handed.\\n1. By the courtyard board you already have a reserve crate, a workbench, and a lathe. Break bent scrap down into parts at the bench, and keep a crowbar in hand: it opens fresh plaster stashes quietly.\\n2. Skip chasing rifles on day one: carry a crowbar or pipe wrench, collect 9mm issue coupons, and check security lockers in the underground Depot and old Metro for Makarovs and CHIZH pump shotguns.\\n3. Once you find a homemade ammo manual and basic repair blueprints, you can press rounds yourself on a lathe."],
    ["/trd/", "9001", "9000", "FL-06", "Courtyard Trader", "",
     ">>9000\\nAnd don't burn scarce rubles at the first stall. Ask neighbors by the lift what they need right now: bring two rolls of electrical tape, a cleaning kit, a flashlight, or a repair dossier and they put the debt on their tab so you can pull ammo, a medkit, or a filter off their shelf cash-free."],
    ["/liq/", "9002", "9000", "FL-06", "Patrol Lead", "",
     ">>9000\\nKeep your descent pacing sane. Gear up in the Flats and the Entryway first, then run Boiler, Archive, and Depot for schematics, clothes, and a sidearm. After that hit the Market and Hydroponics or drop to Metro. Stay out of Infirmary, Substation, Clinic Lab, Cryo Vault, and the deep Reactor until you wear an IP-4 mask with spare filters, burn gel, and PSI stabilizers."],
])

print("Fixed voice show count:", fixed)
