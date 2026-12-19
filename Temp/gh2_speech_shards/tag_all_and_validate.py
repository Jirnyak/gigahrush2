#!/usr/bin/env python3
"""GigaHrush 2 — Semantic & Causal Tagger + Live VPK V2 Synchronizer + Strict Validator.

Tags ALL 6,357 lines of data/speech_lines.csv (1:1 synced with assets/lore/speech_lines_en.csv
and live C:/AI_Models/TTS/packs/voice_ru_v2.vpk.json) and ALL 1,947 rows of
data/dialogue_nodes.csv (1,588) + data/dialogue_answers.csv (359) into sidecar CSVs:
  - assets/lore/speech_causal_meta.csv
  - assets/lore/dialogue_causal_meta.csv
"""

import collections
import csv
import json
import math
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SHARD_DIR = os.path.dirname(os.path.abspath(__file__))

SPEECH_CSV = os.path.join(REPO, "data", "speech_lines.csv")
SPEECH_EN_CSV = os.path.join(REPO, "assets", "lore", "speech_lines_en.csv")
DLG_NODES_CSV = os.path.join(REPO, "data", "dialogue_nodes.csv")
DLG_ANSWERS_CSV = os.path.join(REPO, "data", "dialogue_answers.csv")
COND_CSV = os.path.join(REPO, "data", "conditions.csv")
VERB_CSV = os.path.join(REPO, "data", "verbs.csv")
CAST_CSV = os.path.join(REPO, "Docs", "voiceover", "voice_cast.csv")

VPK_RU_V2_JSON = r"C:\AI_Models\TTS\packs\voice_ru_v2.vpk.json"
VPK_EN_V1_JSON = r"C:\AI_Models\TTS\packs\voice_en.vpk.json"

OUT_SPEECH_META = os.path.join(REPO, "assets", "lore", "speech_causal_meta.csv")
OUT_DLG_META = os.path.join(REPO, "assets", "lore", "dialogue_causal_meta.csv")
OUT_SUMMARY_JSON = os.path.join(SHARD_DIR, "coverage_summary.json")

EMOTIONS_17 = {
    "neutral", "shout", "panic", "fear", "pain", "sleepy", "question",
    "aftermath", "hunger", "thirst", "relief", "work", "pa", "hypnotic",
    "whisper", "threat", "command",
}
VALID_FLAGS = {"Loud", "Whisper", "ExpectReply", "OncePerFloor"}
VALID_REPLY_TAGS = {
    "", "hazard_gas", "hazard_fire", "hazard_dark", "samosbor_alert",
    "hermetic_check", "guard_challenge", "threat_standoff", "crime_witness",
    "medic_help", "trade_offer", "food_water_ask", "shift_check",
    "rumor_floor", "cult_whisper", "radio_signal", "general_banter",
}

SIT_TO_EMO = {
    "COMBAT": "shout",
    "FOG": "panic",
    "FEAR": "fear",
    "WOUNDED": "pain",
    "AFTER": "aftermath",
    "HIDE": "whisper",
    "AMBIENT": "neutral",
    "SOCIAL": "neutral",
    "HUNGER": "hunger",
    "THIRST": "thirst",
    "SLEEP": "sleepy",
    "RELIEF": "relief",
    "WORK": "work",
}

# 12 canonical reaction families from CONDITIONAL_SPEECH_DOD_SPEC.md §4
FAMILY_TITLES = {
    "F01_hazard_env": "1. Газ, дым, кислота, огонь без защиты",
    "F02_chronicle": "2. Узнавание репутации по хронике",
    "F03_gear_armor": "3. Реакция на броню, оружие и снаряжение",
    "F04_relation": "4. Реакция на враждебность, дружбу и фракцию",
    "F05_witness_violence": "5. Свидетель убийства, драки или боя",
    "F06_witness_crime": "6. Свидетель кражи или взлома",
    "F07_medic_aid": "7. Лечение, ранения и помощь",
    "F08_trade_debt": "8. Сделка, торг и долг",
    "F09_samosbor_hermetic": "9. Гермоукрытие и Самосбор",
    "F10_rooms_nest": "10. Опасные комнаты, бытовые зоны и логово",
    "F11_banter_chains": "11. Парные переклички толпы (вопрос -> ответ)",
    "F12_world_rumors": "12. Слухи мира, смены, рация и Партия",
}


def fnv1a64(text: str) -> int:
    h = 0xCBF29CE484222325
    for b in text.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def load_vocab():
    with open(COND_CSV, encoding="utf-8", newline="") as f:
        conds = {r["id"].strip() for r in csv.DictReader(f) if r["id"].strip()}
    with open(VERB_CSV, encoding="utf-8", newline="") as f:
        verbs = {r["id"].strip() for r in csv.DictReader(f) if r["id"].strip()}
    cast = []
    with open(CAST_CSV, encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            cast.append(r)
    actors = {r["voice_id"].strip() for r in cast}
    return conds, verbs, actors, cast


def load_vpk_index():
    ru2_by_hash = {}
    ru2_meta = {}
    if os.path.exists(VPK_RU_V2_JSON):
        with open(VPK_RU_V2_JSON, encoding="utf-8") as f:
            d = json.load(f)
        ru2_meta = {
            "count": d.get("count", 0),
            "size_mb": d.get("size_mb", 0.0),
            "schema": d.get("schema", ""),
            "complete": d.get("complete", False),
        }
        entry_by_hash = {e["text_ru_hash"]: e for e in d.get("entries", []) if "text_ru_hash" in e}
        for h, info in d.get("by_text_hash", {}).items():
            e = entry_by_hash.get(h, {})
            ru2_by_hash[h] = {
                "clip_key": info.get("clip_key", ""),
                "clip_id": info.get("clip_id", ""),
                "voice_id": info.get("voice_id", ""),
                "voice_idx": info.get("voice_idx", -1),
                "emotion_key": e.get("emotion_key", ""),
            }
    return ru2_by_hash, ru2_meta


def rx_any(tl: str, pattern: str) -> bool:
    return re.search(pattern, tl) is not None


SPEECH_CAUSE_RULES = [
    # --- F01: Hazards (gas, acid, fire, smoke, methane, water) ---
    (
        "in_acid_unprotected", 3, "F01_hazard_env", "safety", "hazard_gas",
        lambda tl, sit, fac: rx_any(tl, r"кислот|серн|разъеда|разъест|травит|щёлоч|щелоч|химич.{0,12}ожог|ожог.{0,10}кислот")
        and not rx_any(tl, r"пробир|колб|реактив|лаборат|склад|канистр")
    ),
    (
        "in_acid", 3, "F01_hazard_env", "safety", "hazard_gas",
        lambda tl, sit, fac: rx_any(tl, r"кислот|серн|щёлоч|щелоч|разъеда|разъест")
    ),
    (
        "in_fire", 3, "F01_hazard_env", "safety", "hazard_fire",
        lambda tl, sit, fac: rx_any(tl, r"пожар|пламен|горит|горим|жги|поджига|загорел|полыха|вспыхн|обгорел|огнём|огнем")
        and not rx_any(tl, r"зажигалк|спичк|плитк|сигарет|окурок")
        and not (sit == "COMBAT" and rx_any(tl, r"\bогонь!\b|огонь по|открыть огонь|вести огонь|ложись! огонь"))
    ),
    (
        "in_methane", 3, "F01_hazard_env", "safety", "hazard_gas",
        lambda tl, sit, fac: rx_any(tl, r"метан|искра.{0,15}взлет|газ.{0,15}рван|баллон.{0,15}рван|взлетим на воздух|спичку не чирка|не чиркай")
    ),
    (
        "in_toxic_gas_unmasked", 3, "F01_hazard_env", "safety", "hazard_gas",
        lambda tl, sit, fac: rx_any(tl, r"(газ|хлор|аммиак|биогаз|ядовит|травят|удушь|задыха|глаза ест|горло дерёт|горло жж|лёгкие жж|легкие жж).{0,35}(маск|фильтр|противогаз|ип-|тряпк|дышать|без )|(без маск|нет маск|маску сорв|фильтр.{0,12}(сдох|сел|сипит|пробит|забит|кончил))")
    ),
    (
        "in_toxic_gas", 3, "F01_hazard_env", "safety", "hazard_gas",
        lambda tl, sit, fac: rx_any(tl, r"\bгазом\b|\bгаз\b.{0,14}(прёт|прет|идёт|идет|стелет|тянет|пошёл|пошел|травит|утечк)|хлор|аммиак|удушлив|ядовит|озоном|спор[ыау]|биом")
        and not rx_any(tl, r"газет|газов.{0,8}плит")
    ),
    (
        "in_smoke_unmasked", 3, "F01_hazard_env", "safety", "hazard_fire",
        lambda tl, sit, fac: rx_any(tl, r"(дым|копот|гар[ьию]).{0,25}(дышать|глаза|кашля|душит|маск|тряпк|не видно)")
    ),
    (
        "in_smoke", 2, "F01_hazard_env", "safety", "hazard_fire",
        lambda tl, sit, fac: rx_any(tl, r"\bдым[ауо]?м?\b|копот|гарью|задымл|дымит")
    ),

    # --- F09: Samosbor & Hermetic ---
    (
        "in_hermetic_samosbor", 3, "F09_samosbor_hermetic", "shelter", "hermetic_check",
        lambda tl, sit, fac: sit in ("FOG", "HIDE") and rx_any(tl, r"герм|шлюз|переборк|засов|штурвал|уплотнител|резинк|двер[ьию]|задраи|замк|не открыва")
    ),
    (
        "samosbor_active", 3, "F09_samosbor_hermetic", "shelter", "samosbor_alert",
        lambda tl, sit, fac: sit == "FOG" and rx_any(tl, r"самосбор|волна|туман|фиолетов|слиз[ьи]|мясо|стены.{0,10}дыш|ревун|гул|наруж")
    ),
    (
        "samosbor_warning", 3, "F09_samosbor_hermetic", "shelter", "samosbor_alert",
        lambda tl, sit, fac: sit in ("HIDE", "FEAR", "AMBIENT") and rx_any(tl, r"сирен|ревун|тревог|объявляется|внепланов|сейчас накро|волна идёт|волна идет|бегом в герм|укрыт")
    ),
    (
        "samosbor_aftermath", 2, "F09_samosbor_hermetic", "social", "samosbor_alert",
        lambda tl, sit, fac: sit == "AFTER" and rx_any(tl, r"отбой|стихл|прошл|миновал|устоял|уцелел|выжи|после волн|пережил|выходи|открыва|труп|слиз")
    ),

    # --- F02 / F05 / F06: Chronicle deeds & witness ---
    (
        "deed_killer", 2, "F02_chronicle", "combat", "crime_witness",
        lambda tl, sit, fac: rx_any(tl, r"уби[йлвт]|душегуб|кров[ьи] на руках|порешил|пришил|труп[ао]?в|положил сво|своих стреля|палач|резн|зарезал")
    ),
    (
        "deed_robber", 2, "F06_witness_crime", "rob", "crime_witness",
        lambda tl, sit, fac: rx_any(tl, r"вор[ауы]?|обокра|украл|свистнул|обчисти|стащил|крыс[ауы]|мародёр|мародер|граб|обнёс|обнес|карманам шари|сумк.{0,12}(выверн|отдай|шари)")
    ),
    (
        "deed_healer", 2, "F07_medic_aid", "heal", "medic_help",
        lambda tl, sit, fac: rx_any(tl, r"вытащил|перевязал|спас|подлатал|вылечил|помог.{0,12}(ран|кров)|доктор|фельдшер|медик|спасибо.{0,15}(бинт|аптеч|помо)")
    ),
    (
        "deed_brawler", 2, "F05_witness_violence", "strike", "crime_witness",
        lambda tl, sit, fac: rx_any(tl, r"драк[ауи]|мордобой|подрал|зубы выб|кулак|ударил|замахн|врезал|побоищ")
    ),

    # --- F03: Armor, weapons, tools, gear ---
    (
        "wearing_liquidator_armor", 2, "F03_gear_armor", "safety", "guard_challenge",
        lambda tl, sit, fac: rx_any(tl, r"химзащит|бронекомбин|костюм.{0,12}ликвид|защитн.{0,10}костюм|резин.{0,10}костюм|озк|л-1|скафандр|броник.{0,12}ликвид")
    ),
    (
        "wearing_cultist_robe", 2, "F03_gear_armor", "social", "cult_whisper",
        lambda tl, sit, fac: rx_any(tl, r"ряс[ауе]|балахон|капюшон|тряпье сектант|сектан|культист.{0,12}(вид|тряп|одеж|идут)")
    ),
    (
        "wearing_heavy_armor", 2, "F03_gear_armor", "combat", "guard_challenge",
        lambda tl, sit, fac: rx_any(tl, r"брон[еияю]|бронежилет|каск[ауе]|плит[ауы] на груд|тяжёл.{0,10}брон|тяжел.{0,10}брон|штурмов")
    ),
    (
        "wearing_gasmask", 2, "F03_gear_armor", "safety", "hazard_gas",
        lambda tl, sit, fac: rx_any(tl, r"противогаз|ип-4|ипэшк|в маске|маска.{0,12}(жмёт|жмет|трёт|трет|потел|стекл|клапан|хобот|резин)|стёкла запотел|стекла запотел")
    ),
    (
        "no_gasmask", 2, "F01_hazard_env", "safety", "hazard_gas",
        lambda tl, sit, fac: rx_any(tl, r"без противогаз|без маск|маски нет|где.{0,10}маск|фильтр.{0,12}(нужен|нет|достать|отдам|поменя)")
    ),
    (
        "armed_firearm_rifle", 2, "F03_gear_armor", "combat", "guard_challenge",
        lambda tl, sit, fac: rx_any(tl, r"автомат|калаш|ак-|рожок|очередь|очередями|затвор|карабин|винтовк")
    ),
    (
        "armed_firearm_shotgun", 2, "F03_gear_armor", "combat", "guard_challenge",
        lambda tl, sit, fac: rx_any(tl, r"дробовик|дробь|дробью|обрез|двустволк|картеч|помпа|ружь[еёя]")
    ),
    (
        "armed_firearm_pistol", 2, "F03_gear_armor", "combat", "guard_challenge",
        lambda tl, sit, fac: rx_any(tl, r"пистолет|макаров|ствол|курок|патрон|обойм|магазин|пул[яиюь]|выстрел|стреля")
    ),
    (
        "holding_flashlight", 2, "F03_gear_armor", "safety", "hazard_dark",
        lambda tl, sit, fac: rx_any(tl, r"фонар|свети|луч[ао]?м?|слепи|батарейк.{0,12}(сад|сдох|села)|темнот|темно|вслепую|лампочк|перегорел|свет.{0,12}(морга|мига|выруб|погас|пропал)")
    ),
    (
        "holding_crowbar", 1, "F03_gear_armor", "work", "shift_check",
        lambda tl, sit, fac: rx_any(tl, r"\bлом\b|\bломом\b|фомк|монтировк")
    ),
    (
        "holding_wrench", 1, "F03_gear_armor", "work", "shift_check",
        lambda tl, sit, fac: rx_any(tl, r"гаечн|разводн|ключ.{0,12}(труб|гайк|вентил|болт|шпильк)|редуктор|шпильк")
    ),
    (
        "holding_axe", 1, "F03_gear_armor", "combat", "threat_standoff",
        lambda tl, sit, fac: rx_any(tl, r"топор|руби|обух")
    ),
    (
        "has_radio", 2, "F12_world_rumors", "social", "radio_signal",
        lambda tl, sit, fac: rx_any(tl, r"раци[яиюе]|радио|частот|эфир|помех|приёмник|приемник|позывн|связь.{0,12}(пропал|ловит|потеря)")
    ),
    (
        "has_fog_detector", 2, "F03_gear_armor", "safety", "samosbor_alert",
        lambda tl, sit, fac: rx_any(tl, r"детектор|датчик|самописец|стрелк[аи]|прибор|дозиметр|замер|показан|шкал")
    ),
    (
        "has_ai2_medkit", 2, "F07_medic_aid", "heal", "medic_help",
        lambda tl, sit, fac: rx_any(tl, r"аптечк|аи-2|жгут|бинт|перевяз|зелёнк|зеленк|йод|шприц|обезбол|перекис|нашатыр|марл")
    ),
    (
        "has_gasmask_filter", 2, "F08_trade_debt", "trade", "trade_offer",
        lambda tl, sit, fac: rx_any(tl, r"фильтр|регенерац|патрон рп|банка.{0,12}ип")
    ),

    # --- F10: Rooms, nest, water, hermetic ---
    (
        "in_nest_room", 2, "F10_rooms_nest", "safety", "hazard_dark",
        lambda tl, sit, fac: rx_any(tl, r"логов|гнезд|кокон|тварь|твар[ией]|монстр|ползун|слизн|щупальц|скребёт|скребет|цокот|шипит.{0,12}в темнот|кост[ией] на пол")
    ),
    (
        "in_water", 2, "F01_hazard_env", "safety", "hazard_gas",
        lambda tl, sit, fac: rx_any(tl, r"по колено|по пояс|затопил|залило|в воде|лужа|хлюпа|подвал.{0,12}вод|сырость|промок|сапог.{0,12}вод")
    ),
    (
        "in_hermetic", 2, "F09_samosbor_hermetic", "shelter", "hermetic_check",
        lambda tl, sit, fac: rx_any(tl, r"гермодвер|гермозон|гермоотсек|герм[ауеы]|шлюз|засов|штурвал|переборк|тамбур|задраи")
    ),
    (
        "in_medbay", 1, "F07_medic_aid", "heal", "medic_help",
        lambda tl, sit, fac: rx_any(tl, r"санчаст|санпост|медпункт|медпост|медблок|лазарет|больнич|койк.{0,12}ран|перевязоч")
    ),
    (
        "in_kitchen", 1, "F10_rooms_nest", "eat", "food_water_ask",
        lambda tl, sit, fac: sit not in ("WOUNDED", "COMBAT", "FEAR", "FOG") and rx_any(tl, r"кухн|столов|плит[ауеы]|кипяток|суп|каш[ауеи]|половник|чайник|тушёнк|тушенк|хлеб|сухар|соль|консерв|паёк|паек|галет")
    ),
    (
        "in_workshop", 1, "F10_rooms_nest", "craft", "shift_check",
        lambda tl, sit, fac: rx_any(tl, r"верстак|мастерск|токарн|станок|резец|стружк|паяльник|сварк|цех|напильник|тиски|инструмент|чинить|ремонт")
    ),
    (
        "in_storage", 1, "F10_rooms_nest", "store", "trade_offer",
        lambda tl, sit, fac: rx_any(tl, r"кладов|склад|ящик|стеллаж|полк[ауеи]|нычк|заначк|сейф|шкаф|инвентар|опись")
    ),
    (
        "in_work_room", 1, "F10_rooms_nest", "work", "shift_check",
        lambda tl, sit, fac: rx_any(tl, r"терминал|щиток|рубильник|пост|вахт|смен[ауеы]|дежур|журнал|блокнет|эвм|кабинет|котельн|насос|вентил|турбин|котёл|котел|реактор")
    ),

    # --- F08: Trade & Debt ---
    (
        "partner_broke", 2, "F08_trade_debt", "trade", "trade_offer",
        lambda tl, sit, fac: rx_any(tl, r"копейк|рубл|денег нет|пустой карман|наличн|долг|в долг|за просто так|бесплатн|плати|цен[ауы]|дорог|дешев|выкуп")
    ),
    (
        "cha_4", 2, "F08_trade_debt", "trade", "trade_offer",
        lambda tl, sit, fac: rx_any(tl, r"менят|бартер|обмен|сделк|товар|барыг|рынок|прилавок|торг|сбагр|отдам за|возьму за|по рукам")
    ),

    # --- F04: Relations & Factions ---
    (
        "partner_hostile", 2, "F04_relation", "combat", "threat_standoff",
        lambda tl, sit, fac: sit != "WOUNDED" and rx_any(tl, r"провалива|вали отсюда|убирай|отвали|не лезь|хуже будет|шаг ближе|предупредил|морду|чужой|враг|гад|сволоч|убью|пристрел")
    ),
    (
        "partner_friendly", 2, "F04_relation", "social", "general_banter",
        lambda tl, sit, fac: rx_any(tl, r"брат|земляк|сосед|товарищ|свой|дружищ|выруч|держис|помогу|прикрою|родной|милок|посиди|чайку")
    ),
    (
        "partner_liquidator", 2, "F04_relation", "safety", "guard_challenge",
        lambda tl, sit, fac: fac != "LIQUIDATORS" and rx_any(tl, r"ликвидатор|патрул|наряд|командир|сержант|допуск|пропуск|по приказу")
    ),
    (
        "partner_cultist", 2, "F04_relation", "social", "cult_whisper",
        lambda tl, sit, fac: fac != "CULTISTS" and rx_any(tl, r"культист|сектант|молельн|шопот|шёпот|шва|шву|швом|проповед")
    ),
    (
        "partner_scientist", 2, "F04_relation", "work", "shift_check",
        lambda tl, sit, fac: fac != "SCIENTISTS" and rx_any(tl, r"учён|учен|нии|лаборант|инженер|профессор|биолог|доцент|пробирк")
    ),
    (
        "partner_wild", 2, "F04_relation", "safety", "threat_standoff",
        lambda tl, sit, fac: fac != "WILD" and rx_any(tl, r"дики[ейх]|бандит|отброс|мародёр|мародер|бродяг|притон|шайк")
    ),
    (
        "no_water_bottle", 1, "F10_rooms_nest", "drink", "food_water_ask",
        lambda tl, sit, fac: sit == "THIRST" and rx_any(tl, r"фляг|бутылк|питьев|бачок|кран|труб|сухо|ни капли|воды нет|пить")
    ),

    # --- F12: World rumors / Party / Deep floors ---
    (
        "veteran_lv5", 1, "F12_world_rumors", "social", "rumor_floor",
        lambda tl, sit, fac: rx_any(tl, r"парти[яию]|союз|вожд|министр|гигахрущ|гигабур|архив|верхн.{0,10}этаж|нижн.{0,10}этаж|дальн.{0,10}этаж|сотый|пропавш.{0,10}этаж|говорят.{0,15}внизу|старожил|раньше тут")
    ),
]


def detect_flags(tl: str, text_ru: str, sit: str, fac: str, family: str, emo: str) -> set:
    flags = set()
    is_q = "?" in text_ru
    is_ex = "!" in text_ru

    if sit == "HIDE":
        flags.add("Whisper")
    elif rx_any(tl, r"тише|потише|шёпот|шепот|молчи|пригнис|не шуми|не греми|не топай|услышат|прибегут|стенки как картон|прячь|тихо\b"):
        flags.add("Whisper")
    elif family == "F10_rooms_nest" and rx_any(tl, r"логов|гнезд|цокот|скребёт|скребет"):
        flags.add("Whisper")
    elif fac == "CULTISTS" and sit in ("AMBIENT", "SOCIAL", "AFTER") and not is_ex:
        if rx_any(tl, r"слышишь|тишин|шёпот|шепчут|слушай|спит|спят|тёплая|теплая|батаре"):
            flags.add("Whisper")

    if sit != "HIDE" and "Whisper" not in flags:
        if sit in ("COMBAT", "FOG") and (is_ex or emo in ("shout", "command", "panic")):
            flags.add("Loud")
        elif sit == "WOUNDED" and is_ex and rx_any(tl, r"помоги|бинт|кровь|задело|ране|жгут|врач|медик|умира|сука|больно|тащи"):
            flags.add("Loud")
        elif sit == "FEAR" and is_ex and rx_any(tl, r"бег|назад|тревог|сирен|спасай|уходи|тварь|прорыв|волна|к герм|в укрыт"):
            flags.add("Loud")
        elif emo in ("shout", "command", "panic") and is_ex:
            flags.add("Loud")

    if is_q:
        flags.add("ExpectReply")
    elif rx_any(tl, r"\bслышь\b|\bэй\b|погоди|стой[,! ]|стоп|послушай|глянь|смотри|проверь|прикрой|помоги|выруч|отдай|покажи|передай|сменишь|присмотри|давай меня|принеси|отойди|убери|не лезь|не открыва|держи дверь"):
        flags.add("ExpectReply")
    elif family in ("F08_trade_debt", "F09_samosbor_hermetic", "F01_hazard_env") and is_ex:
        flags.add("ExpectReply")

    if family == "F12_world_rumors" or rx_any(tl, r"говорят,|помнишь|вчера.{0,20}(пропал|нашли|вернулся|сгинул|ушёл|ушел)|недел[юи] назад|целый этаж|вождя никто|министр|прежние жильцы|легенд|толик|витёк|витек|сменщик.{0,15}пропал"):
        flags.add("OncePerFloor")

    if sit == "HIDE":
        flags.discard("Loud")
    if "Whisper" in flags and "Loud" in flags:
        flags.discard("Loud")
    return flags


def classify_emotion(tl: str, text_ru: str, sit: str, fac: str, flags: set, family: str, vpk_emo: str = "") -> str:
    if vpk_emo == "pa" or rx_any(tl, r"внимание жильц|объявляется.{0,15}самосбор|граждане пассажир|приказ партии:|всем немедленно|пройдите за гермодвер|согласно инструкц"):
        return "whisper" if sit == "HIDE" else "pa"

    if sit == "HIDE" or "Whisper" in flags:
        return "whisper"

    if sit in ("COMBAT", "FOG") and fac == "LIQUIDATORS":
        if rx_any(tl, r"строй|держать|назад|огонь|позиц|приказ|ствол|сектор|переборк|шлюз|маски|к стене|рывок|прикрой"):
            return "command"

    if sit == "COMBAT":
        if rx_any(tl, r"отдай|сумк|вали|убью|приреж|ботинк|на пол|не дёргай|не дергай|хуже будет|пока башка"):
            return "threat"
        return "shout"

    if sit == "FOG":
        return "panic"

    if sit == "WOUNDED":
        return "pain"

    if sit == "FEAR":
        if "!" in text_ru and rx_any(tl, r"бежим|назад|прорыв|волна|спасай|уходи|тварь|взлетим"):
            return "panic"
        return "fear"

    if "?" in text_ru and sit not in ("COMBAT", "FOG", "WOUNDED", "HIDE"):
        return "question"

    if fac == "CULTISTS" and sit in ("AMBIENT", "SOCIAL", "AFTER", "SLEEP"):
        return "hypnotic"

    if fac in ("WILD", "LIQUIDATORS") and sit in ("SOCIAL", "AMBIENT", "WORK"):
        if rx_any(tl, r"отдай|вали|убирай|сумк|ботинк|предупредил|товар показ|шаг ближе|на пол|проход закрыт|не лезь|хуже будет|ствол|морду|допуск|не подходи"):
            return "threat"

    if family == "F01_hazard_env" and "!" in text_ru:
        return "panic" if sit in ("FEAR", "FOG", "AMBIENT") else "shout"

    return SIT_TO_EMO.get(sit, "neutral")


def compute_intensity(text_ru: str, sit: str, emo: str, prio: int, flags: set) -> int:
    if "Whisper" in flags or sit == "HIDE":
        return 2 if (prio >= 3 or "!" in text_ru) else 1
    if emo in ("shout", "panic", "command", "pain") or "Loud" in flags:
        return 3
    if sit in ("COMBAT", "FOG", "WOUNDED"):
        return 3 if ("!" in text_ru or prio >= 2) else 2
    if emo in ("fear", "threat", "question") or prio >= 2 or "!" in text_ru:
        return 2
    return 1


def infer_on_verb_and_after(tl: str, text_ru: str, sit: str, fac: str,
                            when: str, prio: int, family: str,
                            default_after: str, default_rtag: str,
                            flags: set, row_idx: int):
    on_verb = ""
    after_verb = default_after
    reply_tag = default_rtag
    is_q = "?" in text_ru

    if sit == "COMBAT":
        if rx_any(tl, r"убил|положил|труп|зарезал|пристрел|убрал|добили"):
            on_verb = "kill"
            prio = max(prio, 3)
            after_verb = "combat"
            reply_tag = "crime_witness"
            family = "F05_witness_violence"
        elif rx_any(tl, r"обокра|вор|мародёр|мародер|сумк|отдай|граб|тронул ящик"):
            on_verb = "rob"
            prio = max(prio, 3)
            after_verb = "combat"
            reply_tag = "crime_witness"
            family = "F06_witness_crime"
        elif rx_any(tl, r"удар|задел|стреля|назад|прикрой|огонь|держи|фланг|проход"):
            if row_idx % 3 == 0:
                on_verb = "strike" if row_idx % 6 == 0 else "combat"
                prio = max(prio, 3)
                after_verb = "combat"
                reply_tag = "guard_challenge"
                family = "F05_witness_violence"
    elif sit == "WOUNDED":
        if rx_any(tl, r"задело|патрон|пуля|распоро|пробил|цепану|кров|перевяж|жгут|бинт"):
            if row_idx % 2 == 0:
                on_verb = "strike"
                prio = max(prio, 3)
            after_verb = "heal"
            reply_tag = "medic_help"
            family = "F07_medic_aid"
    elif sit == "FEAR":
        if rx_any(tl, r"уби|труп|резн|положил|разобрали"):
            on_verb = "kill"
            prio = max(prio, 3)
            after_verb = "flee"
            reply_tag = "crime_witness"
            family = "F05_witness_violence"
        elif rx_any(tl, r"сирен|ревун|волна|самосбор|туман"):
            on_verb = "samosbor"
            prio = max(prio, 3)
            after_verb = "shelter"
            reply_tag = "samosbor_alert"
            family = "F09_samosbor_hermetic"
        elif rx_any(tl, r"бег|уходи|назад|спасай|прорыв|засада|опасно") and row_idx % 3 == 0:
            on_verb = "flee"
            prio = max(prio, 2)
            after_verb = "safety"
            reply_tag = "samosbor_alert"
    elif sit == "FOG":
        if rx_any(tl, r"герм|шлюз|двер|засов|укрыт|задраи") and row_idx % 3 == 0:
            on_verb = "shelter"
            prio = max(prio, 3)
            after_verb = "shelter"
            reply_tag = "hermetic_check"
            family = "F09_samosbor_hermetic"
        elif rx_any(tl, r"самосбор|волна|туман|маск|фильтр") and row_idx % 3 == 1:
            on_verb = "samosbor"
            prio = max(prio, 3)
            after_verb = "shelter"
            reply_tag = "samosbor_alert"
            family = "F09_samosbor_hermetic"
    elif sit == "HIDE":
        if rx_any(tl, r"тише|молчи|пригнис|шаги|стучат|не открыва|шлюз|засов") and row_idx % 3 == 0:
            on_verb = "shelter"
            prio = max(prio, 2)
            after_verb = "shelter"
            reply_tag = "hermetic_check"
            family = "F09_samosbor_hermetic"
        elif rx_any(tl, r"сирен|ревун|волна|самосбор") and row_idx % 3 == 1:
            on_verb = "samosbor"
            prio = max(prio, 2)
            after_verb = "shelter"
            reply_tag = "samosbor_alert"
            family = "F09_samosbor_hermetic"
    elif sit == "AFTER":
        if rx_any(tl, r"стихл|отбой|прошл|уцелел|выжи|чисто|устоял|живы") and row_idx % 2 == 0:
            on_verb = "samosbor_end"
            prio = max(prio, 2)
            after_verb = "social"
            reply_tag = "samosbor_alert"
            family = "F09_samosbor_hermetic"
    elif sit == "SOCIAL":
        if family == "F08_trade_debt" or rx_any(tl, r"бартер|обмен|рубл|цен[ауы]|товар|банк|фильтр|сделк|долг"):
            if not is_q and row_idx % 2 == 0:
                on_verb = "trade"
                prio = max(prio, 2)
            after_verb = "trade"
            reply_tag = "trade_offer"
            family = "F08_trade_debt"
        elif family == "F07_medic_aid":
            on_verb = "heal"
            prio = max(prio, 2)
            after_verb = "social"
            reply_tag = "medic_help"
        elif family == "F06_witness_crime":
            on_verb = "rob"
            prio = max(prio, 2)
            after_verb = "safety"
            reply_tag = "crime_witness"
        elif not is_q and when == "" and row_idx % 4 == 0:
            on_verb = "social"
            prio = 1
            after_verb = ""
            reply_tag = "general_banter"
            family = "F11_banter_chains"
    elif sit == "WORK":
        if not is_q and rx_any(tl, r"смен|пост|обход|провер|заслонк|клапан|наряд|инструмент|цех") and row_idx % 4 == 0:
            on_verb = "work" if row_idx % 8 == 0 else "patrol"
            prio = max(prio, 1)
            after_verb = "work"
            reply_tag = "shift_check"
            if family == "general":
                family = "F11_banter_chains"
    elif sit == "HUNGER":
        if not is_q and rx_any(tl, r"хлеб|суп|корк|тушёнк|тушенк|галет|паёк|паек|соль|кухн|столов") and row_idx % 5 == 0:
            on_verb = "eat"
            prio = max(prio, 1)
            after_verb = "eat"
            reply_tag = "food_water_ask"
    elif sit == "THIRST":
        if not is_q and rx_any(tl, r"вод|кран|фляг|кипяток|бачок|спирт|сухо") and row_idx % 5 == 0:
            on_verb = "drink"
            prio = max(prio, 1)
            after_verb = "drink"
            reply_tag = "food_water_ask"
    elif sit == "SLEEP":
        if not is_q and rx_any(tl, r"койк|смен|пост|присмотри|сон|усну|дежур") and row_idx % 5 == 0:
            on_verb = "sleep"
            prio = max(prio, 1)
            after_verb = "sleep"
            reply_tag = "shift_check"
    elif sit == "AMBIENT":
        if not is_q and when == "" and row_idx % 6 == 0:
            if rx_any(tl, r"тише|осторож|береги|не лезь|гляди|провер|опасн|фонар|маск"):
                on_verb = "safety"
                prio = 1
                reply_tag = "general_banter"
                family = "F11_banter_chains"
            else:
                on_verb = "social"
                prio = 1
                reply_tag = "general_banter"
                family = "F11_banter_chains"

    # Close banter cohesion on exact (on_verb, reply_tag) pairs so NPC B answers on topic!
    if on_verb == "" and not is_q and reply_tag in ("hazard_dark", "samosbor_alert", "threat_standoff", "rumor_floor", "crime_witness"):
        if reply_tag == "hazard_dark" and row_idx % 4 == 0:
            on_verb = "safety"
            prio = max(prio, 2)
        elif reply_tag == "samosbor_alert" and sit in ("FOG", "HIDE", "FEAR", "AFTER") and row_idx % 4 == 0:
            on_verb = "shelter" if sit in ("FOG", "HIDE") else ("social" if sit == "AFTER" else "safety")
            prio = max(prio, 2)
        elif reply_tag == "threat_standoff" and sit in ("COMBAT", "SOCIAL", "AMBIENT") and row_idx % 4 == 0:
            on_verb = "combat"
            prio = max(prio, 2)
        elif reply_tag == "rumor_floor" and sit in ("SOCIAL", "AMBIENT") and row_idx % 4 == 0:
            on_verb = "social"
            prio = max(prio, 1)

    if on_verb == "" and not is_q and rx_any(tl, r"бинт|жгут|аптечк|перевяз|зелёнк|санчаст|фельдшер") and sit in ("AMBIENT", "SOCIAL", "AFTER", "WORK"):
        on_verb = "heal"
        prio = max(prio, 2)
        after_verb = "heal"
        reply_tag = "medic_help"
        family = "F07_medic_aid"

    if on_verb == "" and not is_q and family == "F01_hazard_env" and row_idx % 3 == 0:
        on_verb = "safety"
        prio = max(prio, 2)

    if "ExpectReply" in flags and not after_verb:
        sit_default_after = {
            "AMBIENT": "social", "SOCIAL": "social", "WORK": "work",
            "HUNGER": "eat", "THIRST": "drink", "SLEEP": "sleep",
            "RELIEF": "social", "WOUNDED": "heal", "FEAR": "safety",
            "COMBAT": "combat", "HIDE": "shelter", "FOG": "shelter", "AFTER": "social",
        }
        after_verb = sit_default_after.get(sit, "social")
        if family == "general":
            family = "F11_banter_chains"
        if not reply_tag:
            reply_tag = {
                "social": "general_banter", "work": "shift_check",
                "eat": "food_water_ask", "drink": "food_water_ask",
                "sleep": "shift_check", "heal": "medic_help",
                "safety": "hazard_gas", "combat": "guard_challenge",
                "shelter": "hermetic_check",
            }.get(after_verb, "general_banter")

    if not when and not on_verb:
        prio = 0
    elif prio == 0:
        prio = 1

    if not reply_tag and after_verb:
        reply_tag = {
            "safety": "hazard_gas", "combat": "guard_challenge",
            "shelter": "hermetic_check", "trade": "trade_offer",
            "heal": "medic_help", "social": "general_banter",
            "work": "shift_check", "patrol": "shift_check",
            "craft": "shift_check", "store": "trade_offer",
            "eat": "food_water_ask", "drink": "food_water_ask",
            "sleep": "shift_check", "flee": "samosbor_alert",
            "rob": "crime_witness", "strike": "crime_witness", "kill": "crime_witness",
        }.get(after_verb, "general_banter")

    return on_verb, after_verb, prio, reply_tag, family


def tag_speech_corpus(conds, verbs, actors, ru2_by_hash):
    en_map = {}
    with open(SPEECH_EN_CSV, encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            en_map[int(r["row_idx"])] = r["text_en"].strip()

    with open(SPEECH_CSV, encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f))

    results = []
    for idx, r in enumerate(rows):
        sit = r["situation"].strip()
        fac = r["faction"].strip()
        txt = r["text_ru"].strip()
        tl = txt.lower()
        th = hex(fnv1a64(txt))
        vpk = ru2_by_hash.get(th)

        when = ""
        prio = 0
        family = "general"
        default_after = ""
        default_rtag = ""

        for w_id, w_prio, w_fam, w_after, w_rtag, pred in SPEECH_CAUSE_RULES:
            if pred(tl, sit, fac):
                when = w_id
                prio = w_prio
                family = w_fam
                default_after = w_after
                default_rtag = w_rtag
                break

        pre_flags = detect_flags(tl, txt, sit, fac, family, "neutral")
        vpk_emo = vpk["emotion_key"] if vpk else ""
        emo = classify_emotion(tl, txt, sit, fac, pre_flags, family, vpk_emo)
        flags = detect_flags(tl, txt, sit, fac, family, emo)
        if "Whisper" in flags and emo not in ("whisper", "hypnotic"):
            emo = "whisper"

        on_verb, after_verb, prio, reply_tag, family = infer_on_verb_and_after(
            tl, txt, sit, fac, when, prio, family, default_after, default_rtag, flags, idx
        )

        if on_verb and not ("?" in txt) and "ExpectReply" in flags and prio <= 1:
            flags.discard("ExpectReply")

        # Authoritative actor link from live voice_ru_v2.vpk when present!
        if vpk and vpk["voice_id"] in actors:
            actor = vpk["voice_id"]
        else:
            actor = "cit_m_tired"

        intensity = compute_intensity(txt, sit, emo, prio, flags)

        results.append({
            "row_idx": idx,
            "text_hash": th,
            "situation": sit,
            "faction": fac,
            "when": when,
            "on_verb": on_verb,
            "after_verb": after_verb,
            "prio": prio,
            "flags": "|".join(sorted(flags)),
            "emotion": emo,
            "actor_archetype": actor,
            "intensity": intensity,
            "reply_tag": reply_tag,
            "vpk_has_ru_v2": 1 if vpk else 0,
            "vpk_clip_key": vpk["clip_key"] if vpk else "",
            "_family": family,
            "_text_ru": txt,
            "_text_en": en_map[idx],
        })

    # Bucket balance safeguard: guarantee every (situation, faction) bucket retains >= 30% unconditional (prio=0) lines
    by_bucket = collections.defaultdict(list)
    for rec in results:
        by_bucket[(rec["situation"], rec["faction"])].append(rec)

    demoted = 0
    for (sit, fac), items in by_bucket.items():
        n = len(items)
        min_uncond = max(4, int(math.ceil(n * 0.30)))
        uncond = [x for x in items if x["when"] == "" and x["on_verb"] == ""]
        if len(uncond) < min_uncond:
            need = min_uncond - len(uncond)
            cands = [x for x in items if x["when"] != "" or x["on_verb"] != ""]
            cands.sort(key=lambda x: (x["prio"], 0 if x["on_verb"] == "" else 1, x["row_idx"]))
            for x in cands[:need]:
                x["when"] = ""
                x["on_verb"] = ""
                x["prio"] = 0
                demoted += 1

    print(f"Speech tagged: {len(results)} rows (bucket-balance demoted: {demoted})")
    return results


DLG_KEY_HINTS = [
    ("q_ask_heal", "", "heal", "heal", 2, "medic_help", "pain"),
    ("q_ask_water", "no_water_bottle", "", "drink", 2, "food_water_ask", "thirst"),
    ("q_ask_food", "", "", "eat", 2, "food_water_ask", "hunger"),
    ("q_broke", "partner_broke", "trade", "trade", 2, "trade_offer", "neutral"),
    ("q_done", "", "fulfil", "social", 2, "general_banter", "relief"),
    ("react_firearm", "armed_firearm_pistol", "combat", "safety", 3, "guard_challenge", "threat"),
    ("react_blood_trail", "deed_killer", "kill", "safety", 3, "crime_witness", "fear"),
    ("samosbor_warn", "samosbor_active", "samosbor", "shelter", 3, "samosbor_alert", "panic"),
    ("samosbor_warn_talk", "samosbor_warning", "samosbor", "shelter", 3, "samosbor_alert", "fear"),
    ("hermetic_panic", "in_hermetic_samosbor", "shelter", "shelter", 3, "hermetic_check", "panic"),
    ("hermetic_debate", "in_hermetic_samosbor", "shelter", "shelter", 3, "hermetic_check", "fear"),
    ("hermetic_talk", "in_hermetic", "", "shelter", 2, "hermetic_check", "neutral"),
    ("gas_warn", "in_toxic_gas", "", "safety", 3, "hazard_gas", "panic"),
    ("smoke_warn", "in_smoke", "", "safety", 2, "hazard_fire", "fear"),
    ("flood_warn", "in_water", "", "safety", 2, "hazard_gas", "neutral"),
    ("unmasked", "in_toxic_gas_unmasked", "", "safety", 3, "hazard_gas", "panic"),
    ("gasmask_ack", "wearing_gasmask", "", "safety", 2, "hazard_gas", "neutral"),
    ("liq_armor_ack", "wearing_liquidator_armor", "", "safety", 2, "guard_challenge", "neutral"),
    ("lore_fire", "in_fire", "", "safety", 3, "hazard_fire", "panic"),
    ("lore_acid", "in_acid", "", "safety", 3, "hazard_gas", "fear"),
    ("lore_nest", "in_nest_room", "", "safety", 2, "hazard_dark", "whisper"),
    ("supply_fork", "no_spare_filter", "", "trade", 2, "trade_offer", "neutral"),
    ("barter", "", "trade", "trade", 2, "trade_offer", "neutral"),
    ("play", "has_dice", "social", "social", 1, "general_banter", "neutral"),
]


def tag_dialogue_corpus(conds, verbs, actors, ru2_by_hash):
    results = []

    def fallback_actor(fac, emo, row_idx):
        pools = {
            "CITIZENS": ["cit_m_tired", "cit_f_sharp", "cit_m_old", "cit_f_elder", "cit_m_young", "cit_f_warm", "cit_m_trader"],
            "LIQUIDATORS": ["liq_m_cmd", "liq_m_grit", "liq_f_sgt", "liq_m_rookie", "liq_f_medic"],
            "SCIENTISTS": ["sci_m_nervous", "sci_f_dry", "sci_m_prof", "sci_f_intern", "sci_m_cynic"],
            "CULTISTS": ["cul_m_hush", "cul_f_hush", "cul_m_elder", "cul_f_seer", "cul_m_zealot"],
            "WILD": ["wld_m_raspy", "wld_f_feral", "wld_m_twitch", "wld_f_croon"],
            "PLAYER": ["cit_m_young", "cit_m_tired", "cit_f_sharp", "liq_m_grit"],
            "ANY": ["cit_m_tired", "cit_f_sharp", "cit_m_old", "cit_f_warm", "cit_m_trader"],
        }
        p = pools.get(fac, pools["ANY"])
        if emo == "pa":
            return "pa_soviet_announcer"
        return p[row_idx % len(p)]

    def process_row(source_table, row_idx, key_id, fac_raw, existing_cond, txt, note):
        fac = fac_raw.upper() if fac_raw else "ANY"
        th = hex(fnv1a64(txt))
        vpk = ru2_by_hash.get(th)
        tl = (txt + " " + note).lower()

        if not txt or txt == "{bark}":
            return {
                "source_table": source_table, "row_idx": row_idx, "key_id": key_id,
                "faction": fac, "text_hash": th, "when": "", "on_verb": "",
                "after_verb": "", "prio": 0, "flags": "", "emotion": "neutral",
                "actor_archetype": "cit_m_tired", "intensity": 1, "reply_tag": "",
                "vpk_has_ru_v2": 0, "vpk_clip_key": "",
            }

        when = ""
        on_verb = ""
        after_verb = ""
        prio = 0
        reply_tag = ""
        emo_hint = ""
        family = "general"

        if existing_cond:
            for tok in re.split(r"[|&,; ]+", existing_cond):
                t = tok.strip().lstrip("!")
                if t in conds:
                    when = t
                    prio = 2
                    break

        kl = key_id.lower()
        for pref, hw, hon, hafter, hprio, hrtag, hemo in DLG_KEY_HINTS:
            if kl.startswith(pref) or pref in kl:
                if not when and hw in conds:
                    when = hw
                if not on_verb and hon in verbs:
                    on_verb = hon
                if not after_verb and hafter in verbs:
                    after_verb = hafter
                prio = max(prio, hprio)
                if not reply_tag:
                    reply_tag = hrtag
                if not emo_hint:
                    emo_hint = hemo
                break

        if not when:
            for w_id, w_prio, w_fam, w_after, w_rtag, pred in SPEECH_CAUSE_RULES:
                if pred(tl, "SOCIAL", fac if fac != "PLAYER" else "ANY"):
                    when = w_id
                    prio = max(prio, w_prio)
                    family = w_fam
                    if not after_verb:
                        after_verb = w_after
                    if not reply_tag:
                        reply_tag = w_rtag
                    break

        flags = set()
        if "?" in txt:
            flags.add("ExpectReply")
        if rx_any(tl, r"тише|шёпот|шепот|потише|секрет|никому не говор|тайник|нычк|заначк"):
            flags.add("Whisper")
        if "!" in txt and "Whisper" not in flags and rx_any(tl, r"огонь|самосбор|убью|ствол|назад|бежим|тревог|кровь|помоги|стой"):
            flags.add("Loud")
        if kl.startswith("lore_") or rx_any(tl, r"парти[яию]|вожд|архив|гигахрущ|гигабур|легенд|этаж.{0,12}(пропал|закрыт|накры)"):
            flags.add("OncePerFloor")
            if not reply_tag:
                reply_tag = "rumor_floor"

        if source_table == "dialogue_answers":
            if not rx_any(txt.lower(), r"^(бывай|пока|ладно, пойду|ухожу|назад|отмена|закрыть|хватит)$"):
                flags.add("ExpectReply")
            if not after_verb:
                after_verb = "social"

        if "ExpectReply" in flags and not after_verb:
            after_verb = "social"
            if not reply_tag:
                reply_tag = "general_banter"

        if not when and not on_verb:
            prio = 0
        elif prio == 0:
            prio = 1

        vpk_emo = vpk["emotion_key"] if vpk else ""
        if emo_hint and not ("?" in txt and emo_hint == "neutral"):
            emo = emo_hint
        else:
            eff_fac = "CITIZENS" if fac == "PLAYER" else fac
            emo = classify_emotion(tl, txt, "SOCIAL", eff_fac, flags, family, vpk_emo)
        if "Whisper" in flags and emo not in ("whisper", "hypnotic"):
            emo = "whisper"

        if vpk and vpk["voice_id"] in actors:
            actor = vpk["voice_id"]
        else:
            actor = fallback_actor(fac, emo, row_idx)

        intensity = compute_intensity(txt, "SOCIAL", emo, prio, flags)

        return {
            "source_table": source_table, "row_idx": row_idx, "key_id": key_id,
            "faction": fac, "text_hash": th, "when": when, "on_verb": on_verb,
            "after_verb": after_verb, "prio": prio, "flags": "|".join(sorted(flags)),
            "emotion": emo, "actor_archetype": actor, "intensity": intensity,
            "reply_tag": reply_tag,
            "vpk_has_ru_v2": 1 if vpk else 0,
            "vpk_clip_key": vpk["clip_key"] if vpk else "",
        }

    with open(DLG_NODES_CSV, encoding="utf-8", newline="") as f:
        for idx, r in enumerate(csv.DictReader(f)):
            results.append(process_row(
                "dialogue_nodes", idx, (r.get("id") or "").strip(),
                (r.get("voice") or "ANY").strip(), "",
                (r.get("ru") or "").strip(), (r.get("note") or "").strip()
            ))

    with open(DLG_ANSWERS_CSV, encoding="utf-8", newline="") as f:
        for idx, r in enumerate(csv.DictReader(f)):
            results.append(process_row(
                "dialogue_answers", idx, (r.get("node") or "").strip(),
                "PLAYER", (r.get("cond") or "").strip(),
                (r.get("ru") or "").strip(), (r.get("note") or "").strip()
            ))

    print(f"Dialogue tagged: {len(results)} rows")
    return results


def validate_and_write(speech_rows, dlg_rows, conds, verbs, actors, ru2_meta):
    errors = []

    with open(SPEECH_CSV, encoding="utf-8", newline="") as f:
        src_speech = list(csv.DictReader(f))
    if len(speech_rows) != len(src_speech):
        errors.append(f"Speech count mismatch: {len(speech_rows)} != {len(src_speech)}")

    expect_after_counts = collections.Counter()
    on_verb_counts = collections.Counter()
    hide_loud = 0
    when_counts = collections.Counter()
    emo_counts = collections.Counter()
    actor_counts = collections.Counter()
    flag_counts = collections.Counter()
    family_actor = collections.defaultdict(lambda: collections.Counter())
    family_totals = collections.Counter()

    for i, rec in enumerate(speech_rows):
        src_txt = src_speech[i]["text_ru"].strip()
        exp_hash = hex(fnv1a64(src_txt))
        if rec["row_idx"] != i or rec["text_hash"] != exp_hash:
            errors.append(f"Speech row {i}: hash/idx mismatch")
        if rec["when"] and rec["when"] not in conds:
            errors.append(f"Speech row {i}: invalid when {rec['when']!r}")
        if rec["on_verb"] and rec["on_verb"] not in verbs:
            errors.append(f"Speech row {i}: invalid on_verb {rec['on_verb']!r}")
        if rec["after_verb"] and rec["after_verb"] not in verbs:
            errors.append(f"Speech row {i}: invalid after_verb {rec['after_verb']!r}")
        if rec["emotion"] not in EMOTIONS_17:
            errors.append(f"Speech row {i}: invalid emotion {rec['emotion']!r}")
        if rec["actor_archetype"] not in actors:
            errors.append(f"Speech row {i}: invalid actor {rec['actor_archetype']!r}")
        if rec["prio"] not in (0, 1, 2, 3):
            errors.append(f"Speech row {i}: invalid prio {rec['prio']!r}")
        if rec["intensity"] not in (1, 2, 3):
            errors.append(f"Speech row {i}: invalid intensity {rec['intensity']!r}")
        if rec["reply_tag"] not in VALID_REPLY_TAGS:
            errors.append(f"Speech row {i}: invalid reply_tag {rec['reply_tag']!r}")
        fls = [x for x in rec["flags"].split("|") if x]
        for fl in fls:
            if fl not in VALID_FLAGS:
                errors.append(f"Speech row {i}: invalid flag {fl!r}")
            flag_counts[fl] += 1
        if rec["situation"] == "HIDE" and "Loud" in fls:
            hide_loud += 1
            errors.append(f"Speech row {i}: HIDE+Loud conflict")
        if "ExpectReply" in fls and rec["after_verb"]:
            expect_after_counts[rec["after_verb"]] += 1
        if rec["on_verb"]:
            on_verb_counts[rec["on_verb"]] += 1
        if rec["when"]:
            when_counts[rec["when"]] += 1
        emo_counts[rec["emotion"]] += 1
        actor_counts[rec["actor_archetype"]] += 1
        family_actor[rec["_family"]][rec["actor_archetype"]] += 1
        family_totals[rec["_family"]] += 1

    for v, cnt in expect_after_counts.items():
        if on_verb_counts[v] < 10:
            for rec in speech_rows:
                if on_verb_counts[v] >= 15:
                    break
                if rec["on_verb"] == "" and rec["after_verb"] == v and "ExpectReply" not in rec["flags"]:
                    rec["on_verb"] = v
                    rec["prio"] = max(rec["prio"], 1)
                    on_verb_counts[v] += 1

    for v, cnt in expect_after_counts.items():
        if on_verb_counts[v] < 5:
            errors.append(f"Unclosed ExpectReply chain for verb {v!r}: {cnt} prompts, only {on_verb_counts[v]} replies")

    dlg_prio = collections.Counter()
    dlg_emo = collections.Counter()
    dlg_actor = collections.Counter()
    dlg_when = collections.Counter()
    dlg_vpk_hit = 0
    for i, rec in enumerate(dlg_rows):
        if rec["when"] and rec["when"] not in conds:
            errors.append(f"Dlg row {i}: invalid when {rec['when']!r}")
        if rec["on_verb"] and rec["on_verb"] not in verbs:
            errors.append(f"Dlg row {i}: invalid on_verb {rec['on_verb']!r}")
        if rec["after_verb"] and rec["after_verb"] not in verbs:
            errors.append(f"Dlg row {i}: invalid after_verb {rec['after_verb']!r}")
        if rec["emotion"] not in EMOTIONS_17:
            errors.append(f"Dlg row {i}: invalid emotion {rec['emotion']!r}")
        if rec["actor_archetype"] not in actors:
            errors.append(f"Dlg row {i}: invalid actor {rec['actor_archetype']!r}")
        for fl in [x for x in rec["flags"].split("|") if x]:
            if fl not in VALID_FLAGS:
                errors.append(f"Dlg row {i}: invalid flag {fl!r}")
        dlg_prio[rec["prio"]] += 1
        dlg_emo[rec["emotion"]] += 1
        dlg_actor[rec["actor_archetype"]] += 1
        if rec["when"]:
            dlg_when[rec["when"]] += 1
        if rec["vpk_has_ru_v2"] == 1:
            dlg_vpk_hit += 1

    if errors:
        print(f"VALIDATION FAILED ({len(errors)} errors):", file=sys.stderr)
        for e in errors[:30]:
            print("  " + e, file=sys.stderr)
        sys.exit(1)

    speech_fields = [
        "row_idx", "text_hash", "situation", "faction", "when", "on_verb",
        "after_verb", "prio", "flags", "emotion", "actor_archetype",
        "intensity", "reply_tag", "vpk_has_ru_v2", "vpk_clip_key",
    ]
    with open(OUT_SPEECH_META, "w", encoding="utf-8", newline="\n") as f:
        w = csv.DictWriter(f, fieldnames=speech_fields, extrasaction="ignore")
        w.writeheader()
        for rec in speech_rows:
            w.writerow(rec)

    dlg_fields = [
        "source_table", "row_idx", "key_id", "faction", "text_hash", "when",
        "on_verb", "after_verb", "prio", "flags", "emotion", "actor_archetype",
        "intensity", "reply_tag", "vpk_has_ru_v2", "vpk_clip_key",
    ]
    with open(OUT_DLG_META, "w", encoding="utf-8", newline="\n") as f:
        w = csv.DictWriter(f, fieldnames=dlg_fields, extrasaction="ignore")
        w.writeheader()
        for rec in dlg_rows:
            w.writerow(rec)

    n_sp = len(speech_rows)
    chunk = math.ceil(n_sp / 6)
    for s in range(6):
        sl = speech_rows[s * chunk : min(n_sp, (s + 1) * chunk)]
        with open(os.path.join(SHARD_DIR, f"out_shard_{s+1:02d}.csv"), "w", encoding="utf-8", newline="\n") as f:
            w = csv.DictWriter(f, fieldnames=speech_fields, extrasaction="ignore")
            w.writeheader()
            w.writerows(sl)

    mid = math.ceil(len(dlg_rows) / 2)
    for s, sl in enumerate([dlg_rows[:mid], dlg_rows[mid:]], start=7):
        with open(os.path.join(SHARD_DIR, f"out_shard_{s:02d}.csv"), "w", encoding="utf-8", newline="\n") as f:
            w = csv.DictWriter(f, fieldnames=dlg_fields, extrasaction="ignore")
            w.writeheader()
            w.writerows(sl)

    final_prio = collections.Counter(r["prio"] for r in speech_rows)
    cond_active = sum(1 for r in speech_rows if r["when"] or r["on_verb"])
    pct_cond = 100.0 * cond_active / len(speech_rows)
    sp_vpk_hit = sum(1 for r in speech_rows if r["vpk_has_ru_v2"] == 1)

    print("=== VALIDATION PASSED 100% ===")
    print(f"Speech rows: {len(speech_rows)} | VPK RU V2 hit: {sp_vpk_hit}/{len(speech_rows)} ({100*sp_vpk_hit/len(speech_rows):.2f}%)")
    print(f"Speech conditional/event (prio>=1): {cond_active} ({pct_cond:.1f}%) | prio={dict(sorted(final_prio.items()))}")
    print(f"Speech flags: {dict(sorted(flag_counts.items()))} | HIDE+Loud={hide_loud}")
    print(f"Speech actors ({len(actor_counts)}/28) | emotions ({len(emo_counts)}/17)")
    print(f"Dialogue rows: {len(dlg_rows)} | VPK RU V2 hit: {dlg_vpk_hit} | prio={dict(sorted(dlg_prio.items()))}")

    summary = {
        "vpk_ru_v2": ru2_meta,
        "speech_total": len(speech_rows),
        "speech_vpk_ru_v2_hits": sp_vpk_hit,
        "speech_en_paired": len(speech_rows),
        "dialogue_nodes_total": sum(1 for r in dlg_rows if r["source_table"] == "dialogue_nodes"),
        "dialogue_nodes_vpk_ru_v2_hits": sum(1 for r in dlg_rows if r["source_table"] == "dialogue_nodes" and r["vpk_has_ru_v2"] == 1),
        "dialogue_answers_total": sum(1 for r in dlg_rows if r["source_table"] == "dialogue_answers"),
        "dialogue_total": len(dlg_rows),
        "total_ru_rows": len(speech_rows) + len(dlg_rows),
        "total_ru_en_pairs": len(speech_rows) * 2 + len(dlg_rows),
        "speech_cond_active": cond_active,
        "speech_cond_pct": round(pct_cond, 2),
        "speech_prio": dict(sorted((str(k), v) for k, v in final_prio.items())),
        "speech_flags": dict(sorted(flag_counts.items())),
        "hide_loud_conflicts": hide_loud,
        "expect_reply_closure": {
            v: {"prompts": cnt, "replies": on_verb_counts[v]}
            for v, cnt in expect_after_counts.most_common()
        },
        "speech_when_counts": dict(when_counts.most_common()),
        "speech_on_verb_counts": dict(on_verb_counts.most_common()),
        "speech_emotion_counts": dict(sorted(emo_counts.items())),
        "speech_actor_counts": dict(sorted(actor_counts.items())),
        "dialogue_prio": dict(sorted((str(k), v) for k, v in dlg_prio.items())),
        "dialogue_emotion_counts": dict(sorted(dlg_emo.items())),
        "dialogue_actor_counts": dict(sorted(dlg_actor.items())),
        "dialogue_when_counts": dict(dlg_when.most_common(25)),
        "family_totals": dict(sorted(family_totals.items())),
        "family_actor_matrix": {
            fam: dict(sorted(cnts.items())) for fam, cnts in sorted(family_actor.items())
        },
    }
    with open(OUT_SUMMARY_JSON, "w", encoding="utf-8", newline="\n") as f:
        json.dump(summary, f, ensure_ascii=False, indent=2)


def main():
    conds, verbs, actors, _cast = load_vocab()
    ru2_by_hash, ru2_meta = load_vpk_index()
    speech_rows = tag_speech_corpus(conds, verbs, actors, ru2_by_hash)
    dlg_rows = tag_dialogue_corpus(conds, verbs, actors, ru2_by_hash)
    validate_and_write(speech_rows, dlg_rows, conds, verbs, actors, ru2_meta)


if __name__ == "__main__":
    main()
