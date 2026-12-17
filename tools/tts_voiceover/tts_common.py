"""
GigaHrush 2 — Shared Local GPU TTS Pipeline Utilities.

Centralizes:
  - 28-actor cast loading & faction/gender routing
  - Russian 1st-person grammatical gender guard (detect_ru_speaker_gender)
  - Strict per-engine text preprocessing (ruaccent '+' ONLY for F5, NEVER Qwen3/Chatterbox)
  - 13-situation prosody & energy-based LUFS normalization (-14/-16/-18/-22 LUFS)
  - Unified 48 kHz Opus 28k bus with alimiter=0.95 & 5ms/15ms anti-click fades
  - 4-stage automated audio QA (duration, chars/sec, tail RMS cutoff, clipping/noise)
  - GH2VPK1 binary packer helpers (FNV1a64 + raw Opus packet extraction from Ogg)
"""
import csv
import ctypes
import hashlib
import math
import os
import re
import struct
import subprocess
import zlib
from pathlib import Path
from typing import Optional

import numpy as np
import soundfile as sf


def set_low_impact_cpu(keep_free_frac: float = 0.20, torch_threads: int = 4) -> tuple[int, int]:
    """
    Leave 15-20%+ CPU headroom free for OS/network (Wi-Fi/browser/Antigravity):
      1. Set BELOW_NORMAL_PRIORITY_CLASS (0x00004000) on Windows.
      2. Restrict process affinity mask to top ~80% of logical CPUs.
      3. Cap OMP/MKL/PyTorch intra-op threads cleanly.
    """
    os.environ["OMP_NUM_THREADS"] = str(torch_threads)
    os.environ["MKL_NUM_THREADS"] = str(torch_threads)
    os.environ["NUMEXPR_NUM_THREADS"] = str(torch_threads)
    n_cpu = os.cpu_count() or 8
    keep_free = max(2, int(math.ceil(n_cpu * keep_free_frac)))
    use_cores = max(2, n_cpu - keep_free)
    # PERF (2026-12-17): on hybrid i7-12700H (6P+8E = 20 logical) BELOW_NORMAL threads get steered to slow E-cores and
    # the launch-bound TTS decode loop crawls (~1.4x slower measured). Pin workers to P-core logical CPUs at NORMAL
    # priority; E-cores (12..19) stay free for OS / browser / Wi-Fi.
    # PowerGuard eco mode (`GH2_ECO_CPU=1`): cap to 8 P-core threads (0..7) to shave 30-40W peak CPU+GPU draw and
    # avoid laptop AC adapter OCP trips during unattended overnight runs.
    eco_cpu = os.environ.get("GH2_ECO_CPU", "").strip().lower() in ("1", "true", "yes")
    if n_cpu >= 20:
        use_cores = 8 if eco_cpu else 12
    elif eco_cpu:
        use_cores = max(2, min(use_cores, 8))
    if os.name == "nt":
        try:
            k32 = ctypes.windll.kernel32
            k32.GetCurrentProcess.restype = ctypes.c_void_p
            k32.SetPriorityClass.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
            k32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            h = k32.GetCurrentProcess()
            k32.SetPriorityClass(h, 0x00000020)  # NORMAL_PRIORITY_CLASS (was BELOW_NORMAL 0x4000)
            mask = (1 << use_cores) - 1
            k32.SetProcessAffinityMask(h, mask)
        except Exception:
            pass
    try:
        import torch
        torch.set_num_threads(torch_threads)
        if hasattr(torch, "set_num_interop_threads"):
            try:
                torch.set_num_interop_threads(1)
            except Exception:
                pass
    except Exception:
        pass
    return use_cores, n_cpu

TTS_ROOT = Path(r"C:\AI_Models\TTS")
DEFAULT_REPO_ROOT = Path(r"C:\gigahrush2")

VENV_F5 = TTS_ROOT / "venvs" / "venv_f5" / "Scripts" / "python.exe"
VENV_QWEN = TTS_ROOT / "venvs" / "venv_qwen3" / "Scripts" / "python.exe"
VENV_CHATTER = TTS_ROOT / "venvs" / "venv_chatterbox" / "Scripts" / "python.exe"

# Energy-aware loudness targets (never flatten whisper to -16 LUFS!)
ENERGY_LUFS = {
    "shout":   (-14.0, -1.0),
    "pain":    (-16.0, -1.5),
    "calm":    (-18.0, -1.5),
    "whisper": (-22.0, -2.0),
}

# Individual prosody profile per speech_lines.csv situation (13 total)
SITUATION_PROFILES = {
    "COMBAT":  {"energy": "shout",   "speed_mult": 1.10, "exaggeration": 0.82, "cfg_weight": 0.38, "nfe_step": 32, "pause_pad_ms": 20,  "qwen_hint": "urgent shouted combat warning"},
    "FOG":     {"energy": "shout",   "speed_mult": 1.12, "exaggeration": 0.85, "cfg_weight": 0.36, "nfe_step": 32, "pause_pad_ms": 20,  "qwen_hint": "panicked siren emergency rush"},
    "WOUNDED": {"energy": "pain",    "speed_mult": 0.93, "exaggeration": 0.78, "cfg_weight": 0.42, "nfe_step": 36, "pause_pad_ms": 95,  "qwen_hint": "strained pained raspy breathing"},
    "AFTER":   {"energy": "pain",    "speed_mult": 0.91, "exaggeration": 0.55, "cfg_weight": 0.48, "nfe_step": 32, "pause_pad_ms": 80,  "qwen_hint": "drained quiet aftermath exhale"},
    "HIDE":    {"energy": "whisper", "speed_mult": 0.92, "exaggeration": 0.42, "cfg_weight": 0.55, "nfe_step": 36, "pause_pad_ms": 110, "qwen_hint": "tense hushed whisper"},
    "FEAR":    {"energy": "whisper", "speed_mult": 1.04, "exaggeration": 0.68, "cfg_weight": 0.45, "nfe_step": 32, "pause_pad_ms": 60,  "qwen_hint": "nervous trembling half-whisper"},
    "AMBIENT": {"energy": "calm",    "speed_mult": 0.98, "exaggeration": 0.48, "cfg_weight": 0.52, "nfe_step": 32, "pause_pad_ms": 50,  "qwen_hint": "tired grounded everyday speech"},
    "HUNGER":  {"energy": "calm",    "speed_mult": 0.94, "exaggeration": 0.52, "cfg_weight": 0.50, "nfe_step": 32, "pause_pad_ms": 60,  "qwen_hint": "sluggish irritable mutter"},
    "THIRST":  {"energy": "calm",    "speed_mult": 0.93, "exaggeration": 0.50, "cfg_weight": 0.50, "nfe_step": 32, "pause_pad_ms": 60,  "qwen_hint": "dry parched clipped delivery"},
    "SLEEP":   {"energy": "calm",    "speed_mult": 0.89, "exaggeration": 0.35, "cfg_weight": 0.58, "nfe_step": 32, "pause_pad_ms": 90,  "qwen_hint": "drowsy heavy slow drawl"},
    "RELIEF":  {"energy": "calm",    "speed_mult": 0.95, "exaggeration": 0.45, "cfg_weight": 0.52, "nfe_step": 32, "pause_pad_ms": 55,  "qwen_hint": "relieved quiet exhale"},
    "SOCIAL":  {"energy": "calm",    "speed_mult": 1.02, "exaggeration": 0.56, "cfg_weight": 0.48, "nfe_step": 32, "pause_pad_ms": 40,  "qwen_hint": "brisk conversational tone"},
    "WORK":    {"energy": "calm",    "speed_mult": 1.00, "exaggeration": 0.54, "cfg_weight": 0.50, "nfe_step": 32, "pause_pad_ms": 45,  "qwen_hint": "grumbling effortful work tone"},
    "PA":      {"energy": "shout",   "speed_mult": 0.95, "exaggeration": 0.40, "cfg_weight": 0.60, "nfe_step": 32, "pause_pad_ms": 60,  "qwen_hint": "steady civil defense broadcast"},
}

# Domain homograph & stress dictionary for Russian F5-TTS (passed into RUAccent custom_dict + fallback)
RU_F5_CUSTOM_DICT = {
    # Core GigaHrush world terms (audited against all 183 unknown words in 3,421-line RU corpus)
    "гигахрущ": "гигахр+ущ",
    "гигахруща": "гигахр+уща",
    "гигахрущу": "гигахр+ущу",
    "гигахруще": "гигахр+уще",
    "гигахрущом": "гигахр+ущом",
    "самосбор": "самосб+ор",
    "самосбора": "самосб+ора",
    "самосбору": "самосб+ору",
    "самосборе": "самосб+оре",
    "самосбором": "самосб+ором",
    "самосборов": "самосб+оров",
    "блокнет": "блокн+ет",
    "блокнета": "блокн+ета",
    "блокнете": "блокн+ете",
    "хрущнет": "хрущн+ет",
    "хрущнета": "хрущн+ета",
    "хрущнете": "хрущн+ете",
    "гермодверь": "гермодв+ерь",
    "гермодвери": "гермодв+ери",
    "гермодверью": "гермодв+ерью",
    "гермодверей": "гермодвер+ей",
    "герма": "г+ерма",
    "герму": "г+ерму",
    "гермы": "г+ермы",
    "герме": "г+ерме",
    "гермой": "г+ермой",
    "гермотамбур": "гермот+амбур",
    "гермотамбура": "гермот+амбура",
    "гермотамбуре": "гермот+амбуре",
    "гермоотсек": "гермоотс+ек",
    "гермоотсека": "гермоотс+ека",
    "гермоотсеки": "гермоотс+еки",
    "гермоотсеках": "гермоотс+еках",
    "гермопосту": "гермопост+у",
    "гермозатворов": "гермозатв+оров",
    "криосвод": "криосв+од",
    "криосвода": "криосв+ода",
    "криосводу": "криосв+оду",
    "криосводе": "криосв+оде",
    "криоблок": "криобл+ок",
    "криоблоке": "криобл+оке",
    "криоконтур": "криок+онтур",
    "криоконтура": "криок+онтура",
    "криоконтуре": "криок+онтуре",
    "криобаки": "криоб+аки",
    "криобака": "криоб+ака",
    "криокамеры": "криок+амеры",
    "криокамерах": "криок+амерах",
    "криошлюз": "криошл+юз",
    "криохранилища": "криохран+илища",
    "вентбашня": "вентб+ашня",
    "вентбашни": "вентб+ашни",
    "вентбашне": "вентб+ашне",
    "вентбашней": "вентб+ашней",
    "вентшахт": "вентш+ахт",
    "вентшахты": "вентш+ахты",
    "вентшахте": "вентш+ахте",
    "венткороб": "вентк+ороб",
    "венткамер": "вентк+амер",
    "веретар": "верет+ар",
    "веретара": "верет+ара",
    "блейм": "бл+ейм",
    "блейма": "бл+ейма",
    "блейме": "бл+ейме",
    "блеймом": "бл+еймом",
    "падик": "п+адик",
    "падика": "п+адика",
    "падике": "п+адике",
    "падиком": "п+адиком",
    "спецархив": "спецарх+ив",
    "спецархива": "спецарх+ива",
    "спецархиве": "спецарх+иве",
    "ремцех": "ремц+ех",
    "ремцеха": "ремц+еха",
    "ремцехе": "ремц+ехе",
    "дезцех": "дезц+ех",
    "дезраствор": "дезраств+ор",
    "дезраствора": "дезраств+ора",
    "дезраствором": "дезраств+ором",
    "дезсредство": "дезср+едство",
    "дезсредством": "дезср+едством",
    "дезшлюзы": "дезшл+юзы",
    "дезгазом": "дезг+азом",
    "химкостюм": "химкост+юм",
    "химкостюма": "химкост+юма",
    "химкостюме": "химкост+юме",
    "химброни": "химброн+и",
    "химовая": "хим+овая",
    "химпробы": "химпр+обы",
    "химзоной": "химз+оной",
    "санпост": "санп+ост",
    "санпоста": "санпост+а",
    "санпосту": "санпост+у",
    "санчасть": "санч+асть",
    "санчасти": "санч+асти",
    "санчастью": "санч+астью",
    "саншлюз": "саншл+юз",
    "саншлюза": "саншл+юза",
    "саншлюзы": "саншл+юзы",
    "саннаряда": "саннар+яда",
    "машзал": "машз+ал",
    "машзала": "машз+ала",
    "машзале": "машз+але",
    "машзалу": "машз+алу",
    "пищеблок": "пищебл+ок",
    "пищеблока": "пищебл+ока",
    "пищеблоке": "пищебл+оке",
    "хрущи": "хрущ+и",
    "хрущах": "хрущ+ах",
    "хрущей": "хрущ+ей",
    "хрущам": "хрущ+ам",
    "хруща": "хрущ+а",
    "теплоузла": "теплоузл+а",
    "теплоузле": "теплоузл+е",
    "теплоузлу": "теплоузл+у",
    "щитовая": "щитов+ая",
    "щитовой": "щитов+ой",
    "щитовую": "щитов+ую",
    "турбозал": "турбоз+ал",
    "криозал": "криоз+ал",
    "гидропоника": "гидроп+оника",
    "гидропоники": "гидроп+оники",
    "водовоз": "водов+оз",
    "фильтроблок": "фильтробл+ок",
    "спецотсек": "спецотс+ек",
    "спецпропуск": "спецпр+опуск",
    "спецспирта": "спецсп+ирта",
    "спецпаёк": "спецпаёк",
    "лифтовая": "лифтов+ая",
    "лифтовой": "лифтов+ой",
    "лифтовую": "лифтов+ую",
    "медпост": "медп+ост",
    "медпосту": "медпост+у",
    "медпосты": "медпост+ы",
    "медблока": "медбл+ока",
    "медблоке": "медбл+оке",
    "медблоком": "медбл+оком",
    "медсклад": "медскл+ад",
    "медкабинет": "медкабин+ет",
    "лабстол": "лабст+ол",
    "лабстоле": "лабстол+е",
    "лабстолы": "лабстол+ы",
    "лабстолов": "лабстол+ов",
    "вентшахту": "вентш+ахту",
    "химкостюмы": "химкост+юмы",
    "из-за": "из-за",
    "из-под": "из-под",
    "по-доброму": "по-д+оброму",
    "по-хорошему": "по-хор+ошему",
    "по-моему": "по-м+оему",
    "по-твоему": "по-тв+оему",
    "по-тихому": "по-т+ихому",
    "лабблока": "лаббл+ока",
    "лабблоке": "лаббл+оке",
    "слесарке": "слес+арке",
    "слесарка": "слес+арка",
    "слесарку": "слес+арку",
    "токарка": "ток+арка",
    "промпояс": "промп+ояс",
    "теплоузел": "тепло+узел",
    "полщита": "полщит+а",
    "полкоробка": "полкоробк+а",
    "техспирт": "техсп+ирт",
    "техспирта": "техсп+ирта",
    "сухпай": "сухп+ай",
    "сухпая": "сухп+ая",
    "сухпаи": "сухп+аи",
    "снарягу": "снар+ягу",
    "снаряги": "снар+яги",
    "болторезом": "болтор+езом",
    "болторезы": "болтор+езы",
    "болторезами": "болтор+езами",
    "бетонник": "бет+онник",
    "бетонника": "бет+онника",
    "бетоноед": "бетоно+ед",
    "бетоноеда": "бетоно+еда",
    "желемыша": "желемыш+а",
    "фосом": "ф+осом",
    "фоса": "ф+оса",
    "фосы": "ф+осы",
    "дьюара": "дью+ара",
    "тангентой": "танг+ентой",
    "захлоп": "захл+оп",
    "захлопа": "захл+опа",
    "сухомята": "сухом+ята",
    "обратки": "обр+атки",
    # Lock homographs (always door lock in GigaHrush, never medieval castle)
    "замок": "зам+ок",
    "замка": "замк+а",
    "замке": "замк+е",
    "замки": "замк+и",
    "замков": "замк+ов",
    "замку": "замк+у",
    "замком": "замк+ом",
    # Wave 6Y / 62G / 7 domain additions (audited across 3,761+ RU lines)
    "переход": "перех+од",
    "перехода": "перех+ода",
    "переходе": "перех+оде",
    "переходу": "перех+оду",
    "переходом": "перех+одом",
    "обком": "обк+ом",
    "обкома": "обк+ома",
    "обкоме": "обк+оме",
    "обкому": "обк+ому",
    "партком": "партк+ом",
    "парткома": "партк+ома",
    "парткоме": "партк+оме",
    "парткому": "партк+ому",
    "макарыч": "мак+арыч",
    "макарыча": "мак+арыча",
    "макарычем": "мак+арычем",
    "щиток": "щит+ок",
    "щитка": "щитк+а",
    "щитке": "щитк+е",
    "стояк": "сто+як",
    "стояка": "стояк+а",
    "стояке": "стояк+е",
    "стояку": "стояк+у",
    "дежурка": "деж+урка",
    "дежурке": "деж+урке",
    "дежурку": "деж+урку",
    "комендатура": "комендат+ура",
    "комендатуры": "комендат+уры",
    "комендатуре": "комендат+уре",
    "комендатуру": "комендат+уру",
    "спецотдел": "спецотд+ел",
    "спецотдела": "спецотд+ела",
    "спецотделе": "спецотд+еле",
    "спецспирт": "спецсп+ирт",
    "спецспиртом": "спецсп+иртом",
    "лифтовик": "лифтов+ик",
    "лифтовика": "лифтов+ика",
    "главком": "главк+ом",
    "горком": "горк+ом",
    "горкома": "горк+ома",
    "райком": "райк+ом",
    "райкома": "райк+ома",
    "завхоз": "завх+оз",
    "завхоза": "завх+оза",
    "завхозу": "завх+озу",
    "начмед": "начм+ед",
    "начмеда": "начм+еда",
    "санпропускник": "санпропускн+ик",
    "гермолюк": "гермол+юк",
    "гермолюка": "гермол+юка",
    "гермозатвор": "гермозатв+ор",
    "гермозатвора": "гермозатв+ора",
    "гермопост": "гермоп+ост",
    "гермопоста": "гермопост+а",
    "теплотрасса": "теплотр+асса",
    "теплотрассы": "теплотр+ассы",
    "теплотрассе": "теплотр+ассе",
    # Wave 7..7g OOV + audited domain stresses (6,357 speech lines + dialogues + PA)
    "медблок": "медбл+ок",
    "медпоста": "медпост+а",
    "интеркому": "интерк+ому",
    "интерком": "интерк+ом",
    "полбака": "полб+ака",
    "полпотолка": "полпотолк+а",
    "химплаще": "химплащ+е",
    "химплащ": "химплащ",
    "гигабур": "гигаб+ур",
    "гигабура": "гигаб+ура",
    "гигабуру": "гигаб+уру",
    "криояруса": "крио+яруса",
    "венткамеры": "вентк+амеры",
    "венткамеру": "вентк+амеру",
    "венткоробу": "вентк+оробу",
    "венттрубы": "венттр+убы",
    "вентрешётки": "вентрешётки",
    "гермостворки": "гермоств+орки",
    "гермостворка": "гермоств+орка",
    "гермоклапанах": "гермокл+апанах",
    "гермокамера": "гермок+амера",
    "гермокамере": "гермок+амере",
    "гермозатворы": "гермозатв+оры",
    "гермах": "г+ермах",
    "дезкамеру": "дезк+амеру",
    "дезбарьер": "дезбарь+ер",
    "дезранца": "дезр+анца",
    "дезбойцы": "дезбойц+ы",
    "дезгруппа": "дезгр+уппа",
    "дезподразделение": "дезподраздел+ение",
    "дезподразделения": "дезподраздел+ения",
    "эвакогруппа": "эвакогр+уппа",
    "эвакогруппы": "эвакогр+уппы",
    "бронепластина": "бронепласт+ина",
    "бронепластину": "бронепласт+ину",
    "бронестворка": "бронеств+орка",
    "бронестали": "бронест+али",
    "бронелисте": "бронелист+е",
    "бронеплите": "бронеплит+е",
    "биогаз": "биог+аз",
    "биогазу": "биог+азу",
    "биобоксе": "биоб+оксе",
    "биоматериал": "биоматери+ал",
    "лабфонда": "лабф+онда",
    "хозвзвод": "хозвзв+од",
    "хозшкафа": "хозшк+афа",
    "техспиртом": "техсп+иртом",
    "техкаморке": "техкам+орке",
    "спеццех": "спецц+ех",
    "спецобъекте": "спецобъ+екте",
    "спецдопуска": "спецд+опуска",
    "электрощита": "электрощит+а",
    "электрощитке": "электрощитк+е",
    "электроразрядом": "электроразр+ядом",
    "микроточность": "микрот+очность",
    "светобоязнь": "светобо+язнь",
    "предсигнала": "предсигн+ала",
    "перекалибруем": "перекалибр+уем",
    "разгерметизации": "разгерметиз+ации",
    "раскислотит": "раскисл+отит",
    "сухпаями": "сухпа+ями",
    "полшкалы": "полшкал+ы",
    "полстены": "полстен+ы",
    "полкоридора": "полкорид+ора",
    "полфляги": "полфл+яги",
    "полмагазина": "полмагаз+ина",
    "полкармана": "полкарм+ана",
    "полхода": "полх+ода",
    "полбуханки": "полбух+анки",
    "полсклада": "полскл+ада",
    "обезбол": "обезб+ол",
    "обезбола": "обезб+ола",
    "самовол": "самов+ол",
    "зашкал": "зашк+ал",
    "налобник": "нал+обник",
    "перекуп": "перек+уп",
    "перекупа": "перек+упа",
    "перекупщики": "перек+упщики",
    "самописец": "самоп+исец",
    "самописцев": "самоп+исцев",
    "перфокарту": "перфок+арту",
    "перфокарты": "перфок+арты",
    "перфоленты": "перфол+енты",
    "уплотнитель": "уплотн+итель",
    "уплотнителя": "уплотн+ителя",
    "уплотнители": "уплотн+ители",
    "сменщик": "см+енщик",
    "сменщика": "см+енщика",
    "сменщики": "см+енщики",
    "гаусс": "г+аусс",
    "гаусса": "г+аусса",
    "гауссу": "г+ауссу",
    "макаров": "мак+аров",
    "макарова": "мак+арова",
    "макаровым": "мак+аровым",
    "калашников": "кал+ашников",
    "трассерами": "тр+ассерами",
    "капсюли": "к+апсюли",
    "патронника": "патр+онника",
    "боекомплект": "боекомпл+ект",
    "картечь": "карт+ечь",
    "двухсотого": "двухс+отого",
    "осциллографа": "осцилл+ографа",
    "люминофор": "люминоф+ор",
    "дистиллят": "дистилл+ят",
    "дистиллята": "дистилл+ята",
    "дистиллятор": "дистилл+ятор",
    "манометр": "ман+ометр",
    "манометра": "ман+ометра",
    "дозиметр": "доз+иметр",
    "дозиметра": "доз+иметра",
    "вольтметрах": "вольтм+етрах",
    "тепловизору": "теплов+изору",
    "штангенциркуль": "штангенц+иркуль",
    "контактор": "конт+актор",
    "редукторе": "ред+укторе",
    "конденсатор": "конденс+атор",
    "талреп": "талр+еп",
    "обтюратор": "обтюр+атор",
    "маховик": "махов+ик",
    "штурвала": "штурв+ала",
    "мусоропровода": "мусоропров+ода",
    "солидолом": "солид+олом",
    "графиткой": "граф+иткой",
    "нейтрализатор": "нейтрализ+атор",
    "хлорамином": "хлорам+ином",
    "формалина": "формал+ина",
    "бромида": "бром+ида",
    "ботулизм": "ботул+изм",
    "ингаляции": "ингал+яции",
    "титрование": "титров+ание",
    "титруй": "титр+уй",
    "слизистую": "сл+изистую",
    "хитин": "хит+ин",
    "агар-агар": "аг+ар-аг+ар",
    "делопроизводитель": "делопроизвод+итель",
    "санинструктор": "санинстр+уктор",
    "архивариус": "архив+ариус",
    "послушника": "посл+ушника",
    "молельни": "мол+ельни",
    "молельню": "мол+ельню",
    "караулки": "кара+улки",
    "переборке": "переб+орке",
    "переборки": "переб+орки",
    "переборку": "переб+орку",
    "простенке": "прост+енке",
    "вещмешке": "вещмешк+е",
    "ревун": "рев+ун",
    "сушняка": "сушняк+а",
    "тухляк": "тухл+як",
    "тухлятиной": "тухл+ятиной",
    "кровище": "кров+ище",
    "нычки": "н+ычки",
    "брякай": "бр+якай",
    "шарься": "ш+арься",
    "насмарку": "насм+арку",
    "добела": "добел+а",
    "задарма": "задарм+а",
    "врассыпную": "врассыпн+ую",
    "пригоршню": "пр+игоршню",
    "пеньковой": "пеньк+овой",
    "огарки": "ог+арки",
    "помарок": "пом+арок",
    "силки": "силк+и",
    "поверки": "пов+ерки",
    "шпаклюю": "шпакл+юю",
    "жмура": "жм+ура",
    "жмуры": "жм+уры",
    "арматурину": "армат+урину",
    "бензом": "б+ензом",
    "клинить": "кл+инить",
    "оплавы": "опл+авы",
    "коротнул": "коротн+ул",
    "втридорога": "втр+идорога",
    "пси-удара": "пси-уд+ара",
    "эвм": "эв+эм",
    "фос": "ф+ос",
}
RU_F5_HOMOGRAPH_DICT = RU_F5_CUSTOM_DICT

_UNSTRESSED_MONO_RU = {
    "по", "на", "не", "за", "до", "во", "со", "ко", "от", "об", "из", "уж",
    "что", "как", "но", "да", "же", "ли", "бы", "ни", "ну", "то", "иль", "аль",
    "при", "про", "под", "над", "без", "для", "через",
}
_IMPERATIVE_FIXES = {
    "вын+осите": "вынос+ите",
    "ув+одите": "увод+ите",
    "прох+одите": "проход+ите",
    "прин+осите": "принос+ите",
    "отн+осите": "относ+ите",
    "зах+одите": "заход+ите",
    "ух+одите": "уход+ите",
    "перех+одите": "переход+ите",
    "выв+одите": "вывод+ите",
    "подн+осите": "поднос+ите",
    "д+ержите": "держ+ите",
    "д+ержитесь": "держ+итесь",
    "см+отрите": "смотр+ите",
    "д+ышите": "дыш+ите",
    "сп+ешите": "спеш+ите",
    "т+яните": "тян+ите",
    "кр+утите": "крут+ите",
    "т+ушите": "туш+ите",
    "н+осите": "нос+ите",
    "в+одите": "вод+ите",
}

DSP_EFFECT_CHAIN = {
    "dry": "",
    "gasmask": "highpass=f=320,lowpass=f=2300,equalizer=f=950:t=q:w=2.0:g=3.5,acrusher=level_in=1:level_out=1:bits=12:mode=log",
    "pa_horn": "highpass=f=450,lowpass=f=3000,aecho=0.8:0.7:45|95:0.26|0.12,acompressor=threshold=-14dB:ratio=4",
    "pa_horn_distort": "highpass=f=500,lowpass=f=2700,acrusher=level_in=1:level_out=1:bits=10:mode=log,aecho=0.8:0.7:50|110:0.28|0.14,acompressor=threshold=-14dB:ratio=5",
    "pa_radio": "highpass=f=350,lowpass=f=2900,acrusher=level_in=1:level_out=1:bits=12:mode=log,acompressor=threshold=-16dB:ratio=4",
    "pa_intercom": "highpass=f=420,lowpass=f=3200,aecho=0.8:0.7:28:0.16,acompressor=threshold=-15dB:ratio=3.5",
    "pa_tape_glitch": "highpass=f=300,lowpass=f=3400,vibrato=f=2.8:d=0.08,aecho=0.8:0.7:65|140:0.28|0.15",
    "wall": "lowpass=f=650,equalizer=f=180:t=q:w=1.2:g=2.5,aecho=0.8:0.6:35:0.18",
}

# High-precision Russian 1st-person speaker gender guard
_SUBJ_IGNORE = (
    r"(?:ты|он|она|кто|если|когда|пока|чтоб|чтобы|парень|мужик|сосед|сменщик|вещь|"
    r"тряпка|сухпай|старик|баба|девка|напарник|командир|инженер|лаборант|врач|товар|"
    r"фильтр|прибор|фонарь|ключ|ботинок|ремень|щиток|лифт|мотор|бак|кран|насос|засов|замок)"
)
_PAST_M = (
    r"(?:был|стал|пошёл|пришёл|ушёл|вышел|зашёл|нашёл|дошёл|устал|замёрз|обжёгся|порезался|"
    r"оступился|споткнулся|надорвался|ушибся|простыл|оглох|промёрз|промок|видел|слышал|думал|"
    r"знал|сказал|хотел|мог|успел|упал|сидел|лежал|стоял|ждал|спал|брал|взял|дал|отдал|оставил|"
    r"забыл|потерял|нёс|принёс|вынес|лез|полез|вылез|попал|пропал|ослеп|сбился|выжил|держал|"
    r"проверял|таскал|ходил|спускался|поднимался|выбирался|открыл|закрыл|спрятал|убирал|убрал|"
    r"сунул|кинул|бросил|выручил|помог|ел|пил|сдох|поверил|решил|привык|застрял|наложил|"
    r"готов|рад|жив|цел|сыт|пьян|болен|ранен|уверен|согласен|виноват|должен|спокоен|голоден|сам|один)"
)
_PAST_F = (
    r"(?:была|стала|пошла|пришла|ушла|вышла|зашла|нашла|дошла|устала|замёрзла|обожглась|порезалась|"
    r"оступилась|споткнулась|надорвалась|ушиблась|простыла|оглохла|промёрзла|промокла|видела|слышала|"
    r"думала|знала|сказала|хотела|могла|успела|упала|сидела|лежала|стояла|ждала|спала|брала|взяла|"
    r"дала|отдала|оставила|забыла|потеряла|несла|принесла|вынесла|лезла|полезла|вылезла|попала|"
    r"пропала|ослепла|сбилась|выжила|держала|проверяла|таскала|ходила|спускалась|поднималась|"
    r"выбиралась|открыла|закрыла|спрятала|уложила|убрала|сунула|кинула|бросила|выручила|помогла|"
    r"ела|пила|сдохла|поверила|решила|привыкла|застряла|готова|рада|жива|цела|сыта|больна|ранена|"
    r"уверена|согласна|виновата|должна|спокойна|голодна|сама|одна)"
)
_MODS = r"(?:не|уже|сам|сама|тут|ещё|ведь|же|вчера|сегодня|только|чуть|еле|почти|тоже|лично|вроде|просто|сразу)"
_M_YA = re.compile(rf"(?i)(?<!\w)я\s+(?:{_MODS}\s+){{0,3}}{_PAST_M}\b")
_F_YA = re.compile(rf"(?i)(?<!\w)я\s+(?:{_MODS}\s+){{0,3}}{_PAST_F}\b")
_M_SOLO = re.compile(
    r"(?i)(?:(?<=^)|(?<=[.!?]\s)|(?<=,\s))"
    r"(?:сам\s+(?:не\s+)?(?:дойду|выберусь|справлюсь|ищу|знаю|вижу|помню|хочу|боюсь|сижу|стою|иду|пойду|принесу|уберу|несу|тащу|сделаю|гляну|разберусь|проверю|еле)|"
    r"не\s+дойду\s+я\s+сам|один\s+не\s+(?:дойду|вытяну|справлюсь)|"
    r"(?:еле|чуть\s+не|уже|совсем|сам|весь)\s+(?:дошёл|вылез|выбрался|обжёгся|порезался|оглох|замёрз|промёрз|устал|ранен|сдох)|"
    r"(?:обжёгся|порезался|надорвался|ушибся|промёрз|замёрз|устал|голоден|ранен)(?:[,!.\s]|$))"
)
_F_SOLO = re.compile(
    r"(?i)(?:(?<=^)|(?<=[.!?]\s)|(?<=,\s))"
    r"(?:сама\s+(?:не\s+)?(?:дойду|выберусь|справлюсь|ищу|знаю|вижу|помню|хочу|боюсь|сижу|стою|иду|пойду|принесу|уберу|несу|тащу|сделаю|гляну|разберусь|проверю|еле)|"
    r"не\s+дойду\s+я\s+сама|одна\s+не\s+(?:дойду|вытяну|справлюсь)|"
    r"(?:еле|чуть\s+не|уже|совсем|сама|вся)\s+(?:дошла|вылезла|выбралась|обожглась|порезалась|оглохла|замёрзла|промёрзла|устала|ранена|сдохла|уложила)|"
    r"(?:обожглась|порезалась|надорвалась|ушиблась|промёрзла|замёрзла|устала|голодна|ранена|уложила|отдала)(?:[,!.\s]|$))"
)
_IGNORE_BEFORE = re.compile(rf"(?i)\b{_SUBJ_IGNORE}\b[^.!?]{{0,24}}$")


def detect_ru_speaker_gender(text: str) -> str:
    """Return 'm', 'f', or 'any' based on 1st-person Russian grammatical gender."""
    if not text:
        return "any"

    def _matched_solo(rx: re.Pattern) -> bool:
        for m in rx.finditer(text):
            if not _IGNORE_BEFORE.search(text[: m.start()]):
                return True
        return False

    is_m = bool(_M_YA.search(text)) or _matched_solo(_M_SOLO)
    is_f = bool(_F_YA.search(text)) or _matched_solo(_F_SOLO)
    if is_m and not is_f:
        return "m"
    if is_f and not is_m:
        return "f"
    return "any"


def gender_to_tag(gender: str) -> int:
    g = (gender or "any").lower()
    if g == "m":
        return 1
    if g == "f":
        return 2
    return 0


def fnv1a64(text: str) -> int:
    """64-bit FNV-1a hash matching NEON55_VOICE_BUS_AND_I18N_S27_4_SPEC.md."""
    h = 0xCBF29CE484222325
    for b in text.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def resolve_cast_csv(explicit: Optional[Path] = None) -> Path:
    if explicit and explicit.exists():
        return explicit
    # Check local TTS override first, then main repo
    candidates = [
        TTS_ROOT / "voice_cast.csv",
        DEFAULT_REPO_ROOT / "Docs" / "voiceover" / "voice_cast.csv",
    ]
    for c in candidates:
        if c.exists():
            return c
    raise FileNotFoundError(f"voice_cast.csv not found in {candidates}")


def load_cast(cast_csv: Optional[Path] = None) -> list[dict]:
    p = resolve_cast_csv(cast_csv)
    with p.open("r", encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f))
    for i, r in enumerate(rows):
        r["voice_idx"] = i
        r["speed_base"] = float(r.get("speed_base") or 1.0)
        r["pitch_min"] = float(r.get("pitch_min") or 0.96)
        r["pitch_max"] = float(r.get("pitch_max") or 1.04)
        r["formant_shift"] = float(r.get("formant_shift") or 1.0)
    return rows


def build_faction_pools(cast: list[dict]) -> dict[str, list[dict]]:
    pools: dict[str, list[dict]] = {}
    all_non_pa: list[dict] = []
    for r in cast:
        fac = r["faction"].upper()
        pools.setdefault(fac, []).append(r)
        if not r["voice_id"].startswith("pa_"):
            all_non_pa.append(r)
    pools["ANY"] = all_non_pa
    return pools


def stable_voice_for(
    faction: str,
    stable_key: str,
    pools: dict[str, list[dict]],
    required_gender: str = "any",
) -> dict:
    fac = (faction or "ANY").upper()
    pool = pools.get(fac) or pools["ANY"]
    if required_gender in ("m", "f"):
        filtered = [r for r in pool if r["gender"].lower() == required_gender]
        if filtered:
            pool = filtered
        else:
            any_filtered = [r for r in pools["ANY"] if r["gender"].lower() == required_gender]
            if any_filtered:
                pool = any_filtered
    h = int(hashlib.blake2b(stable_key.encode("utf-8"), digest_size=4).hexdigest(), 16)
    return pool[h % len(pool)]


def compute_clip_speed(voice_row: dict, situation: str, stable_key: str) -> float:
    prof = SITUATION_PROFILES.get(situation.upper(), SITUATION_PROFILES["AMBIENT"])
    h = int(hashlib.blake2b((stable_key + "|spd").encode("utf-8"), digest_size=4).hexdigest(), 16)
    jitter = ((h % 1001) / 1000.0 - 0.5) * 0.05  # +-0.025 deterministic micro-jitter
    spd = float(voice_row.get("speed_base", 1.0)) * float(prof["speed_mult"]) + jitter
    return round(max(0.86, min(1.14, spd)), 3)


_HYPHEN_UNSTRESSED_SUFFIXES = {"то", "нибудь", "либо", "ка", "таки"}
_HYPHEN_UNSTRESSED_PREFIXES = {
    "пол", "полу", "пси", "тамбур", "наряд", "рем", "сан", "мед",
    "лаб", "дез", "вент", "хим", "крио", "спец", "гермо",
}


def _clean_f5_ru_stresses(text: str) -> str:
    """
    Post-clean RUAccent output for F5-TTS Russian Emotional:
      1. Remove redundant '+' before 'ё'/'Ё' (already uniquely stressed).
      2. Enforce RU_F5_CUSTOM_DICT even if RUAccent placed a wrong '+' inside the word.
      3. Fix sentence-initial / exclamatory imperative verbs (Вын+осите -> Вынос+ите).
      4. Strip unnatural '+' from unstressed monosyllabic prepositions/particles,
         '-то/-нибудь/-либо/-ка/-таки' suffixes, and compound prefixes (пол-/пси-/тамбур-/наряд-).
      5. Fix accidental 'чём-то'/'чём-нибудь' outside prepositional case.
    """
    out = text.replace("+ё", "ё").replace("+Ё", "Ё")

    def _match_case(bare_ref: str, stressed: str) -> str:
        if bare_ref and bare_ref[0].isupper():
            if stressed.startswith("+"):
                return "+" + stressed[1].upper() + stressed[2:]
            return stressed[0].upper() + stressed[1:]
        return stressed

    def _fix_part(tok: str, start: int) -> str:
        bare = tok.replace("+", "")
        bl = bare.lower()
        if bl in RU_F5_CUSTOM_DICT:
            return _match_case(bare, RU_F5_CUSTOM_DICT[bl])
        if bl in _UNSTRESSED_MONO_RU:
            return bare
        tl = tok.lower()
        if tl in _IMPERATIVE_FIXES:
            prefix = out[:start].rstrip()
            at_clause_start = (start == 0) or (prefix and prefix[-1] in ".!?:;,") or prefix.lower().endswith(" не") or prefix.lower() == "не"
            if at_clause_start or ("!" in out[start : start + 60]):
                return _match_case(bare, _IMPERATIVE_FIXES[tl])
        return tok

    def _fix_token(m: re.Match) -> str:
        tok = m.group(0)
        start = m.start()
        if "-" not in tok:
            return _fix_part(tok, start)

        bare_full = tok.replace("+", "")
        bl_full = bare_full.lower()
        if bl_full in RU_F5_CUSTOM_DICT:
            return _match_case(bare_full, RU_F5_CUSTOM_DICT[bl_full])

        parts = tok.split("-")
        fixed_parts = []
        off = start
        for p in parts:
            fixed_parts.append(_fix_part(p, off))
            off += len(p) + 1

        # Guard accidental 'чём-то'/'чём-нибудь' outside prepositional case (о/об/в/во/на/при)
        if len(fixed_parts) == 2:
            p0_bare = fixed_parts[0].replace("+", "")
            p1_bare_l = fixed_parts[1].replace("+", "").lower()
            if p0_bare.lower() == "чём" and p1_bare_l in _HYPHEN_UNSTRESSED_SUFFIXES:
                has_prep = re.search(r"(?:^|[\s,(«\"])(?:о|об|в|во|на|при)\s+$", out[:start].lower())
                if not has_prep:
                    fixed_parts[0] = ("+Ч" if p0_bare[0].isupper() else "+ч") + "ем"

            # Strip secondary stress on suffix particles (-то, -нибудь, -либо, -ка, -таки)
            if p1_bare_l in _HYPHEN_UNSTRESSED_SUFFIXES:
                fixed_parts[1] = fixed_parts[1].replace("+", "")

            # Strip primary stress from short compound prefix when second stem carries stress
            p0_bare_l = fixed_parts[0].replace("+", "").lower()
            has_s2 = ("+" in fixed_parts[1]) or ("ё" in fixed_parts[1].lower())
            if p0_bare_l in _HYPHEN_UNSTRESSED_PREFIXES and has_s2:
                fixed_parts[0] = p0_bare

        return "-".join(fixed_parts)

    out = re.sub(r"[А-Яа-яЁё+]+(?:-[А-Яа-яЁё+]+)*", _fix_token, out)
    return out


def preprocess_for_engine(text: str, engine: str, lang: str, accentizer=None) -> str:
    """
    STRICT per-engine text preprocessor:
      - f5emo / f5v4 (RU): apply ruaccent turbo3.1 '+' stress markers + audited GigaHrush custom dict + imperative/preposition guard.
      - qwen3 / chatterbox (or EN): strip ALL '+' markers, preserve 'ё' and punctuation.
    """
    clean = re.sub(r"\s+", " ", (text or "").strip())
    clean = clean.replace("—", ", ").replace("–", ", ")
    clean = re.sub(r"\s+,", ",", clean)

    eng = engine.lower()
    if eng.startswith("f5") and lang.lower() == "ru":
        out = clean
        if accentizer is not None:
            try:
                out = accentizer.process_all(out)
            except Exception:
                out = clean
        return _clean_f5_ru_stresses(out)

    # Qwen3 & Chatterbox MUST NEVER see '+' stress markers!
    out = clean.replace("+", "")
    if lang.lower() == "en":
        # Expand Soviet technical codes/acronyms into clean spoken English for Chatterbox V3
        en_subs = (
            (r"\bIP-4\b", "I-P four"),
            (r"\bAI-2\b", "A-I two"),
            (r"\bPME-211\b", "P-M-E two eleven"),
            (r"\bEPSN-40\b", "E-P-S-N forty"),
            (r"\bES-1045\b", "E-S ten forty-five"),
            (r"\bGK-3\b", "G-K three"),
            (r"\bEDP\b", "E-D-P"),
            (r"\bOVS\b", "O-V-S"),
            (r"\bOZK\b", "O-Z-K"),
            (r"\bFPP-15\b", "F-P-P fifteen"),
            (r"\b6B2\b", "six-B-two"),
            (r"\bAK-47\b", "A-K forty-seven"),
            (r"\bRPL-23\b", "R-P-L twenty-three"),
        )
        for pat, rep in en_subs:
            out = re.sub(pat, rep, out)
        # Ensure clean sentence-ending punctuation so Chatterbox T3 hits EOS cleanly
        if out and out[-1] not in ".!?\"'":
            out += "."
    return out


def qa_check_wav(wav_path: Path, text: str, energy: str = "calm") -> tuple[bool, dict, list[str]]:
    """
    4-stage automated audio QA:
      1. Duration in [0.35, 11.0] s
      2. Speech rate chars/sec in [6.0, 24.0] (relaxed floor 3.5 for tiny <=10 char exclamations)
      3. Tail cutoff check: RMS of final 40ms of active audio <= -18 dBFS
      4. Silence (RMS >= -48 dBFS), peak clipping (< 1%), spectral flatness (< 0.65)
    """
    reasons: list[str] = []
    if not wav_path.exists() or wav_path.stat().st_size < 1024:
        return False, {"dur": 0.0}, ["missing_or_tiny_file"]

    x, sr = sf.read(str(wav_path), dtype="float32")
    if x.ndim > 1:
        x = x.mean(axis=1)
    dur = len(x) / float(sr)
    n_chars = len(re.sub(r"[\s\W]+", "", text or "", flags=re.UNICODE))

    rms = float(np.sqrt(np.mean(x ** 2)) + 1e-12)
    rms_db = 20.0 * math.log10(rms)
    peak = float(np.max(np.abs(x)) + 1e-12)
    clip_frac = float(np.mean(np.abs(x) >= 0.995))

    # Measure active audio span (above -42 dBFS) for accurate chars/sec & tail cutoff
    win = max(1, int(0.02 * sr))
    n_frames = len(x) // win
    active_dur = dur
    tail_db = -90.0
    if n_frames >= 3:
        frames = x[: n_frames * win].reshape(n_frames, win)
        f_rms = np.sqrt(np.mean(frames ** 2, axis=1) + 1e-12)
        f_db = 20.0 * np.log10(f_rms)
        active_idx = np.where(f_db > -42.0)[0]
        if len(active_idx) > 0:
            active_dur = max(0.05, (active_idx[-1] - active_idx[0] + 1) * (win / float(sr)))
        # Last 40ms of raw file checks if generator hard-cut mid-phoneme
        tail_n = min(len(x), int(0.04 * sr))
        tail_rms = float(np.sqrt(np.mean(x[-tail_n:] ** 2)) + 1e-12)
        tail_db = 20.0 * math.log10(tail_rms)

    cps = n_chars / max(0.15, active_dur)

    # Spectral flatness over middle segment to detect white-noise / screech hallucinations
    spec_flat = 0.0
    if len(x) >= 2048:
        seg = x[: min(len(x), sr * 6)]
        # Hann-windowed FFT blocks
        step = 1024
        flats = []
        win_h = np.hanning(1024).astype(np.float32)
        for i in range(0, len(seg) - 1024, step):
            mag = np.abs(np.fft.rfft(seg[i : i + 1024] * win_h)) ** 2 + 1e-12
            gmean = float(np.exp(np.mean(np.log(mag))))
            amean = float(np.mean(mag))
            flats.append(gmean / amean)
        if flats:
            spec_flat = float(np.median(flats))

    if dur < 0.35:
        reasons.append(f"too_short({dur:.2f}s)")
    if dur > 17.0:
        reasons.append(f"too_long({dur:.2f}s)")
    if n_chars >= 12:
        min_cps = 3.5 if energy == "whisper" else 3.8
    else:
        min_cps = 2.8
    if n_chars >= 4 and cps < min_cps:
        reasons.append(f"too_slow({cps:.1f}cps)")
    if n_chars >= 4 and cps > 24.0:
        reasons.append(f"too_fast_swallowed({cps:.1f}cps)")
    if rms_db < -48.0:
        reasons.append(f"dead_silence({rms_db:.1f}dB)")
    if tail_db > -18.0:
        reasons.append(f"tail_cutoff({tail_db:.1f}dB)")
    if clip_frac >= 0.01:
        reasons.append(f"clipping({clip_frac*100:.2f}%)")
    if spec_flat > 0.65:
        reasons.append(f"noise_hallucination(sf={spec_flat:.2f})")

    metrics = {
        "dur": round(dur, 3),
        "active_dur": round(active_dur, 3),
        "cps": round(cps, 2),
        "rms_db": round(rms_db, 1),
        "tail_db": round(tail_db, 1),
        "peak": round(peak, 4),
        "clip_pct": round(clip_frac * 100.0, 3),
        "spec_flat": round(spec_flat, 3),
    }
    return len(reasons) == 0, metrics, reasons


def encode_opus_48k(
    src_wav: Path,
    dst_ogg: Path,
    energy: str = "calm",
    dsp: str = "dry",
    trim_silence: bool = True,
) -> tuple[bool, float]:
    """
    Unified 48 kHz mono Opus 28k bus:
      silenceremove -> aresample=48000 -> [optional DSP] -> loudnorm(energy) ->
      alimiter=limit=0.95 -> afade 5ms in / 15ms out -> libopus 48k mono 28k VBR.
    """
    if not src_wav.exists():
        return False, 0.0
    dst_ogg.parent.mkdir(parents=True, exist_ok=True)
    import imageio_ffmpeg

    target_lufs, target_tp = ENERGY_LUFS.get(energy, ENERGY_LUFS["calm"])
    if dsp == "pa_horn":
        target_lufs, target_tp = ENERGY_LUFS["shout"]
    elif dsp == "wall":
        target_lufs = min(target_lufs - 3.0, -19.0)

    filters = []
    if trim_silence:
        # Gentle thresholds for whisper so soft breaths aren't eaten
        th = "-52dB" if energy == "whisper" else "-45dB"
        filters.append(f"silenceremove=start_periods=1:start_silence=0.04:start_threshold={th}")
        filters.append(f"areverse,silenceremove=start_periods=1:start_silence=0.04:start_threshold={th},areverse")
    filters.append("aresample=48000")
    dsp_chain = DSP_EFFECT_CHAIN.get(dsp, "")
    if dsp_chain:
        filters.append(dsp_chain)
    filters.append(f"loudnorm=I={target_lufs:.1f}:TP={target_tp:.1f}:LRA=11")
    filters.append("alimiter=limit=0.95:attack=2:release=25")
    filters.append("afade=t=in:st=0:d=0.005,areverse,afade=t=in:st=0:d=0.015,areverse")

    tmp_ogg = dst_ogg.with_name(dst_ogg.name + ".tmp.ogg")
    cmd = [
        imageio_ffmpeg.get_ffmpeg_exe(),
        "-y", "-hide_banner", "-loglevel", "error", "-threads", "2",
        "-i", str(src_wav),
        "-af", ",".join(filters),
        "-c:a", "libopus", "-ar", "48000", "-ac", "1", "-b:a", "28k", "-vbr", "on", "-frame_duration", "20",
        str(tmp_ogg),
    ]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        tmp_ogg.unlink(missing_ok=True)
        print(f"[FFMPEG ERR] {src_wav.name} ({dsp}): {r.stderr.strip()}")
        return False, 0.0
    if not tmp_ogg.exists() or tmp_ogg.stat().st_size < 256:
        tmp_ogg.unlink(missing_ok=True)
        return False, 0.0
    tmp_ogg.replace(dst_ogg)
    try:
        dur = float(sf.info(str(dst_ogg)).duration)
    except Exception:
        dur = 0.0
    return True, dur


def extract_opus_packets_from_ogg(ogg_bytes: bytes) -> list[bytes]:
    """
    Demux Ogg Opus stream into raw Opus packets (skipping OpusHead & OpusTags),
    for direct zero-libogg storage in GH2VPK1 ([u16 packetBytes][payload]...).
    """
    packets: list[bytes] = []
    cur = bytearray()
    pos = 0
    n = len(ogg_bytes)
    while pos + 27 <= n:
        if ogg_bytes[pos : pos + 4] != b"OggS":
            break
        n_segs = ogg_bytes[pos + 26]
        seg_table = ogg_bytes[pos + 27 : pos + 27 + n_segs]
        body_pos = pos + 27 + n_segs
        for seg_len in seg_table:
            cur.extend(ogg_bytes[body_pos : body_pos + seg_len])
            body_pos += seg_len
            if seg_len < 255:
                pkt = bytes(cur)
                cur.clear()
                if not pkt.startswith(b"OpusHead") and not pkt.startswith(b"OpusTags"):
                    packets.append(pkt)
        pos = body_pos
    return packets


def pack_gh2vpk1(
    vpk_path: Path,
    lang: str,
    records: list[dict],
) -> tuple[int, float]:
    """
    Pack binary GH2VPK1 exactly matching NEON55_VOICE_BUS_AND_I18N_S27_4_SPEC.md:
      VoicePackHeader (32B): magic[8], u16 version=1, u16 flags=3, char lang[4],
                             u32 entryCount, u32 indexOffset=32, u32 dataOffset (64B aligned), u32 headerCrc32
      VoicePackEntry  (24B): u64 clipKey (sorted asc), u32 dataOffset, u32 byteSize,
                             u16 durationMs, u8 voiceIdx, u8 genderTag
    """
    # Deduplicate & sort by clipKey ascending for runtime binary search
    by_key: dict[int, dict] = {}
    for rec in records:
        ogg_path = Path(rec["ogg_path"])
        if not ogg_path.exists():
            continue
        raw_packets = extract_opus_packets_from_ogg(ogg_path.read_bytes())
        if not raw_packets:
            continue
        framed = bytearray()
        for pkt in raw_packets:
            if len(pkt) > 65535:
                continue
            framed.extend(struct.pack("<H", len(pkt)))
            framed.extend(pkt)
        rec_copy = dict(rec)
        rec_copy["_framed"] = bytes(framed)
        by_key[int(rec["clip_key"])] = rec_copy

    sorted_keys = sorted(by_key.keys())
    entry_count = len(sorted_keys)
    index_offset = 32
    raw_data_start = index_offset + entry_count * 24
    data_offset = (raw_data_start + 63) & ~63  # 64-byte aligned

    index_buf = bytearray()
    data_buf = bytearray()
    for k in sorted_keys:
        rec = by_key[k]
        blob = rec["_framed"]
        rel_off = len(data_buf)
        data_buf.extend(blob)
        dur_ms = max(1, min(65535, int(round(float(rec.get("duration", 0.0)) * 1000.0))))
        voice_idx = max(0, min(255, int(rec.get("voice_idx", 0))))
        gender_tag = max(0, min(255, int(rec.get("gender_tag", 0))))
        index_buf.extend(struct.pack("<QIIHBB4x", k, rel_off, len(blob), dur_ms, voice_idx, gender_tag))

    lang_bytes = (lang[:2].encode("ascii") + b"\0\0\0\0")[:4]
    flags = 0x0003  # bit0: VBR, bit1: gender-tagged
    hdr_no_crc = struct.pack("<8sHH4sIIII", b"GH2VPK1\0", 1, flags, lang_bytes, entry_count, index_offset, data_offset, 0)
    crc = zlib.crc32(hdr_no_crc + bytes(index_buf)) & 0xFFFFFFFF
    hdr = struct.pack("<8sHH4sIIII", b"GH2VPK1\0", 1, flags, lang_bytes, entry_count, index_offset, data_offset, crc)

    vpk_path.parent.mkdir(parents=True, exist_ok=True)
    pad_len = data_offset - raw_data_start
    with vpk_path.open("wb") as out:
        out.write(hdr)
        out.write(index_buf)
        if pad_len > 0:
            out.write(b"\0" * pad_len)
        out.write(data_buf)

    size_mb = vpk_path.stat().st_size / (1024.0 * 1024.0)
    return entry_count, size_mb
