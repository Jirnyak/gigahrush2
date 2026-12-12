#!/usr/bin/env python3
"""Generate src/game/sound_table.h from data/sounds.csv.

ЗВУК МИРА — строка таблицы (CANON S35 п.6, core-closure.md §00.3 Р4, шаги ЗВ1–ЗВ2, ЗВ-Д1):
род для слуха тел, громкость источника и жизнь шума; тембр — синтез строки в кадрах
базиса. Событие называет строку (`SoundRow`), запись шума несёт её номер, голос
звучит по номеру. Дальность не пишется: её даёт судья слуха из громкости — 1/r по
пути, стены, углы, воздух — пока уровень у слушателя выше фона.

Тембр — модальный синтез: обертоны `кратность:вес:спад_мс` от основной частоты
(вес — амплитуда синуса), у каждого свой спад, общее скольжение частоты за длину
звука; белый шум со своим весом (СКЗ) и спадом. Микшер раскладывает это в кадр
базиса: частоты в слоты, шум — в полосы.

Род не копируется сюда списком: генератор читает `enum class NoiseSource` из
src/game/noise.h; имя в CSV — перечислитель в snake_case, в таблицу идёт его
номер (таблица не включает noise.h — noise.h включает её). Перестановку
перечислителей ловит `tables_fresh`.

Столбцы:
    id        — имя строки, ASCII snake_case; перечислитель `SoundRow`;
    kind      — род шума для слуха тел (NoiseSource без None);
    level_db  — уровень звукового давления источника на 1 м, дБ, 0 < L <= 194
                (194 дБ — предел неискажённой волны в воздухе при 1 атм);
    life_ms   — жизнь шума, мс, 1..65535;
    file      — дубли звука через пробел, путь от data/sounds/ (`[a-z0-9_]` и `/`,
                `.wav`); kSoundTakeMax — наибольшее число дублей у строки таблицы,
                потолка в генераторе нет; голос берёт один дубль на раз; пусто —
                звучит синтез строки; нет файла на диске — отказ генерации;
    f0_hz     — основная частота, Гц, > 0;
    partials  — обертоны через пробел, `кратность:вес:спад_мс` (вес — амплитуда
                на 1 м в цифровой шкале), до
                kSoundPartialMax; пусто — звук из одного шума;
    glide     — во сколько раз частота уйдёт к концу звука (1 — стоит), > 0;
    noise     — СКЗ белого шума, >= 0 (0 — без шума);
    noise_decay_ms — спад шума, мс, > 0 при noise > 0;
    len_ms    — длина звука, мс, 1..65535;
    pitch_var_pct — разброс высоты голоса, ± %, 0..PITCH_VAR_TOP (0 — без разброса);
                потолок: верхняя частота базиса 20 кГц × 1.1 = 22 кГц ниже
                Найквиста 24 кГц;
    level_var_db  — разброс громкости голоса, ± дБ, 0..LEVEL_VAR_TOP. Разброс —
                шкура уха: судья слуха тел слышит level_db без него;
    ref_j     — энергия удара, Дж, при которой строка звучит level_db; пусто — строка
                не звук удара. Удар энергии E звучит level_db + 10·lg(E / ref_j);
    note      — довод строки (не читается).

Шаг называет вещество: столбец `step` в data/materials.csv — имя строки рода
footstep. У каждого твёрдого вещества он обязан быть, у текучего — пуст (подошве не
на что встать). Генератор пишет `kMaterialStep` по номеру вещества; у текучего —
`SoundRow::Count`.

Удар называет вещество, о которое ударились: столбец `impact` в data/materials.csv —
имя строки с `ref_j`. У твёрдого обязателен, у текучего пуст (сквозь текучее тело не
бьётся). Генератор пишет `kMaterialImpact` так же, как `kMaterialStep`.

Взрыв называет вещество-наполнитель: столбец `blast_sound` — имя строки с `ref_j`. У
вещества с `blast_g_per_kg` > 0 обязателен, у прочих пуст. Таблица — `kMaterialBlast`.

    python tools/gen_sound_table.py
"""
import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "sounds.csv")
MATERIALS_CSV = os.path.join(REPO, "data", "materials.csv")
NOISE_H = os.path.join(REPO, "src", "game", "noise.h")
SOUND_DIR = os.path.join(REPO, "data", "sounds")
OUT_PATH = os.path.join(REPO, "src", "game", "sound_table.h")
COLUMNS = ["id", "kind", "level_db", "life_ms", "file", "f0_hz", "partials",
           "glide", "noise", "noise_decay_ms", "len_ms", "pitch_var_pct",
           "level_var_db", "ref_j", "note"]
PARTIAL_MAX = 8
AUDIBLE_TOP_HZ = 20000.0
LEVEL_TOP_DB = 194.0
PITCH_VAR_TOP = 10.0
LEVEL_VAR_TOP = 12.0


def die(msg):
    sys.stderr.write("gen_sound_table: %s\n" % msg)
    sys.exit(1)


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def snake(name):
    return re.sub(r"(?<!^)(?=[A-Z])", "_", name).lower()


def noise_kinds(text):
    m = re.search(r"enum\s+class\s+NoiseSource\s*:\s*std::uint8_t\s*\{([^}]*)\}", text)
    if not m:
        die("enum class NoiseSource not found in %s" % NOISE_H)
    members = [t.strip() for t in m.group(1).split(",") if t.strip()]
    kinds = {}
    for i, t in enumerate(members):
        name, _, init = t.partition("=")
        name = name.strip()
        if init.strip() and int(init.strip(), 0) != i:
            die("NoiseSource::%s = %s breaks the 0..N order the table relies on"
                % (name, init.strip()))
        if name not in ("None", "Count"):
            kinds[snake(name)] = i
    if not kinds:
        die("NoiseSource has no members")
    return kinds


def fnum(x):
    return repr(float(x)) + "f"


def parse_partials(rid, text, f0, glide):
    out = []
    for tok in text.split():
        parts = tok.split(":")
        if len(parts) != 3:
            die("%s: partial %r is not кратность:вес:спад_мс" % (rid, tok))
        try:
            mult, weight, decay = (float(v) for v in parts)
        except ValueError:
            die("%s: partial %r must be three numbers" % (rid, tok))
        if not mult > 0.0:
            die("%s: partial %r: кратность must be > 0" % (rid, tok))
        if not weight >= 0.0:
            die("%s: partial %r: вес must be >= 0" % (rid, tok))
        if not decay > 0.0:
            die("%s: partial %r: спад must be > 0 ms" % (rid, tok))
        if f0 * mult * max(1.0, glide) >= AUDIBLE_TOP_HZ:
            die("%s: partial %r reaches %.0f Hz, at or above %.0f Hz"
                % (rid, tok, f0 * mult * max(1.0, glide), AUDIBLE_TOP_HZ))
        out.append((mult, weight, decay))
    if len(out) > PARTIAL_MAX:
        die("%s: %d partials, kSoundPartialMax is %d" % (rid, len(out), PARTIAL_MAX))
    return out


def parse_takes(rid, text):
    out = []
    for name in text.split():
        if not re.fullmatch(r"[a-z0-9_]+(/[a-z0-9_]+)*\.wav", name):
            die("%s: file %r must be `[a-z0-9_]` path parts ending in .wav" % (rid, name))
        if name in out:
            die("%s: take %r listed twice" % (rid, name))
        if not os.path.isfile(os.path.join(SOUND_DIR, *name.split("/"))):
            die("%s: data/sounds/%s does not exist" % (rid, name))
        out.append(name)
    if len(out) > 255:
        die("%s: %d takes do not fit the u8 take count" % (rid, len(out)))
    return out


def main():
    text = open(NOISE_H, encoding="utf-8").read()
    kinds = noise_kinds(text)

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != COLUMNS:
            die("columns %r, expected %r" % (reader.fieldnames, COLUMNS))
        rows = list(reader)
    if not rows:
        die("no rows")

    out = []
    ids = set()
    for r in rows:
        if None in r:
            die("row %s: лишние столбцы — запятая в неэкранированном поле" % r.get("id"))
        rid = r["id"].strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", rid):
            die("id %r must be ASCII snake_case starting with a letter" % rid)
        if rid in ids:
            die("duplicate id %r" % rid)
        ids.add(rid)
        kind = r["kind"].strip()
        if kind not in kinds:
            die("%s: kind %r is not one of %s" % (rid, kind, ", ".join(sorted(kinds))))
        try:
            level = float(r["level_db"])
            life = int(r["life_ms"])
        except ValueError:
            die("%s: level_db, life_ms must be numbers" % rid)
        if not 0.0 < level <= LEVEL_TOP_DB:
            die("%s: level_db %r outside (0, %.0f]" % (rid, level, LEVEL_TOP_DB))
        if not 1 <= life <= 65535:
            die("%s: life_ms %d outside 1..65535 (u16)" % (rid, life))
        takes = parse_takes(rid, r["file"])
        try:
            f0 = float(r["f0_hz"])
            glide = float(r["glide"])
            noise = float(r["noise"])
            ndecay = float(r["noise_decay_ms"])
            length = int(r["len_ms"])
        except ValueError:
            die("%s: f0_hz, glide, noise, noise_decay_ms, len_ms must be numbers" % rid)
        if not f0 > 0.0:
            die("%s: f0_hz %r must be > 0" % (rid, f0))
        if not glide > 0.0:
            die("%s: glide %r must be > 0" % (rid, glide))
        if not noise >= 0.0:
            die("%s: noise %r must be >= 0" % (rid, noise))
        if noise > 0.0 and not ndecay > 0.0:
            die("%s: noise_decay_ms must be > 0 when noise > 0" % rid)
        if not 1 <= length <= 65535:
            die("%s: len_ms %d outside 1..65535 (u16)" % (rid, length))
        try:
            pvar = float(r["pitch_var_pct"])
            lvar = float(r["level_var_db"])
            refj = float(r["ref_j"]) if r["ref_j"].strip() else 0.0
        except ValueError:
            die("%s: pitch_var_pct, level_var_db, ref_j must be numbers" % rid)
        if r["ref_j"].strip() and not refj > 0.0:
            die("%s: ref_j %r must be > 0 J or empty" % (rid, refj))
        if not 0.0 <= pvar <= PITCH_VAR_TOP:
            die("%s: pitch_var_pct %r outside 0..%.0f" % (rid, pvar, PITCH_VAR_TOP))
        if not 0.0 <= lvar <= LEVEL_VAR_TOP:
            die("%s: level_var_db %r outside 0..%.0f" % (rid, lvar, LEVEL_VAR_TOP))
        partials = parse_partials(rid, r["partials"], f0, glide)
        if not partials and noise == 0.0:
            die("%s: no partials and no noise — the row is silent" % rid)
        timbre = (fnum(f0), fnum(glide), fnum(noise), fnum(ndecay), length, partials,
                  fnum(pvar / 100.0), fnum(lvar), fnum(refj))
        out.append((rid, camel(rid), kind, kinds[kind], repr(level), life,
                    r["note"].strip().replace("*/", "* /"), timbre, takes, refj))
    if len(out) >= 255:
        die("%d rows do not fit the u8 row of Noise (255 is the sentinel)" % len(out))
    take_max = max(1, max(len(o[8]) for o in out))
    row_of = {o[0]: o for o in out}

    with open(MATERIALS_CSV, encoding="utf-8", newline="") as fh:
        mats = list(csv.DictReader(fh))
    steps = []
    impacts = []
    blasts = []
    for i, m in enumerate(mats):
        name = m["name"].strip()
        if int(m["id"]) != i:
            die("materials.csv: row %d (%s) has id %s — the step table is indexed by id"
                % (i, name, m["id"]))
        step = (m.get("step") or "").strip()
        impact = (m.get("impact") or "").strip()
        blast = (m.get("blast_sound") or "").strip()
        try:
            explosive = float(m["blast_g_per_kg"] or 0) > 0.0
        except ValueError:
            die("materials.csv %s: blast_g_per_kg must be a number" % name)
        if not explosive:
            if blast:
                die("materials.csv %s: blast_sound %r without blast_g_per_kg — нечему взрываться"
                    % (name, blast))
            blasts.append((name, None))
        else:
            if blast not in row_of:
                die("materials.csv %s: explosive needs blast_sound — the name of a sounds.csv row, got %r"
                    % (name, blast))
            if row_of[blast][9] <= 0.0:
                die("materials.csv %s: blast_sound %r has no ref_j" % (name, blast))
            blasts.append((name, row_of[blast][1]))
        if m["phase"].strip() != "solid":
            if step:
                die("materials.csv %s: phase %s names step %r — подошве не на что встать"
                    % (name, m["phase"].strip(), step))
            if impact:
                die("materials.csv %s: phase %s names impact %r — сквозь текучее тело не бьётся"
                    % (name, m["phase"].strip(), impact))
            steps.append((name, None))
            impacts.append((name, None))
            continue
        if impact not in row_of:
            die("materials.csv %s: solid needs impact — the name of a sounds.csv row, got %r"
                % (name, impact))
        if row_of[impact][9] <= 0.0:
            die("materials.csv %s: impact %r has no ref_j — not an impact sound"
                % (name, impact))
        impacts.append((name, row_of[impact][1]))
        if step not in row_of:
            die("materials.csv %s: solid needs step — the name of a sounds.csv row, got %r"
                % (name, step))
        if row_of[step][2] != "footstep":
            die("materials.csv %s: step %r is kind %s, not footstep"
                % (name, step, row_of[step][2]))
        steps.append((name, row_of[step][1]))

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("""// GENERATED by tools/gen_sound_table.py from data/sounds.csv — do not
// hand-edit. Edit the CSV and re-run the generator; `tables_fresh` and
// `source_rules` fail on drift.
#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

inline constexpr std::uint8_t kSoundCount = %du;
inline constexpr std::uint8_t kSoundPartialMax = %du;
inline constexpr std::uint8_t kSoundTakeMax = %du;

enum class SoundRow : std::uint8_t {
""" % (len(out), PARTIAL_MAX, take_max))
        for o in out:
            fh.write("    %s,\n" % o[1])
        fh.write("""    Count
};

struct SoundPartial {
    float mult;
    float weight;
    float decayMs;
};

struct SoundDef {
    const char* id;
    float levelDb;
    std::uint16_t lifeMs;
    std::uint8_t kind;
    std::uint8_t takeCount;
    const char* take[kSoundTakeMax];
    float f0Hz;
    float glide;
    float noiseRms;
    float noiseDecayMs;
    std::uint16_t lenMs;
    float pitchVar;
    float levelVarDb;
    float refJ;
    std::uint8_t partialCount;
    SoundPartial partial[kSoundPartialMax];
};

inline constexpr SoundDef kSoundDefs[kSoundCount] = {
""")
        for (rid, _, kind, kidx, level, life, note, timbre, takes, _) in out:
            f0, glide, noise, ndecay, length, partials, pvar, lvar, refj = timbre
            plist = ", ".join("{%s, %s, %s}" % (fnum(m), fnum(w), fnum(d))
                              for (m, w, d) in partials)
            tlist = ", ".join("\"%s\"" % t for t in takes)
            fh.write("    // %s: %s\n" % (kind, note))
            fh.write("    {\"%s\", %sf, %du, %du, %du, {%s}, %s, %s, %s, %s, %du, %s, %s, %s, %du, {%s}},\n"
                     % (rid, level, life, kidx, len(takes), tlist, f0, glide, noise,
                        ndecay, length, pvar, lvar, refj, len(partials), plist))
        fh.write("""};

inline const SoundDef& sound_def(SoundRow r) {
    return kSoundDefs[static_cast<std::size_t>(r) < kSoundCount
                          ? static_cast<std::size_t>(r)
                          : 0u];
}

""")
        fh.write("inline constexpr std::uint16_t kMaterialStepCount = %du;\n\n" % len(steps))
        fh.write("inline constexpr SoundRow kMaterialStep[kMaterialStepCount] = {\n")
        for name, enum in steps:
            fh.write("    SoundRow::%s,  // %s\n" % (enum or "Count", name))
        fh.write("};\n\n")
        fh.write("inline constexpr SoundRow kMaterialImpact[kMaterialStepCount] = {\n")
        for name, enum in impacts:
            fh.write("    SoundRow::%s,  // %s\n" % (enum or "Count", name))
        fh.write("};\n\n")
        fh.write("inline constexpr SoundRow kMaterialBlast[kMaterialStepCount] = {\n")
        for name, enum in blasts:
            fh.write("    SoundRow::%s,  // %s\n" % (enum or "Count", name))
        fh.write("""};

} // namespace giga::game
""")
    sys.stderr.write("gen_sound_table: wrote %d sounds to %s\n" % (len(out), OUT_PATH))


if __name__ == "__main__":
    main()
