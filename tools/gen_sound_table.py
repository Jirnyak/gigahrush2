#!/usr/bin/env python3
"""Generate src/game/sound_table.h from data/sounds.csv.

ЗВУК МИРА — строка таблицы (CANON S35 п.6, core-closure.md §00.3 Р4, шаги ЗВ1–ЗВ2):
род для слуха тел, радиус, жизнь и тяжесть шума; тембр — синтез строки в кадрах
базиса. Событие называет строку (`SoundRow`), запись шума несёт её номер, голос
звучит по номеру. Событие с выводом (ствол, взрыв, шаг) строит свой радиус от
радиуса строки: потолок у ствола и взрыва, опора под множитель груза у шага —
сам вывод живёт у события в коде.

Тембр — модальный синтез: обертоны `кратность:вес:спад_мс` от основной частоты
(вес — амплитуда синуса), у каждого свой спад, общее скольжение частоты за длину
звука; белый шум со своим весом (СКЗ) и спадом. Микшер раскладывает это в кадр
базиса: частоты в слоты, шум — в полосы.

Род не копируется сюда списком: генератор читает `enum class NoiseSource` из
src/game/noise.h; имя в CSV — перечислитель в snake_case, в таблицу идёт его
номер (таблица не включает noise.h — noise.h включает её). Перестановку
перечислителей ловит `tables_fresh`. Потолок тяжести — `kNoiseSeverityMax`
оттуда же.

Столбцы:
    id        — имя строки, ASCII snake_case; перечислитель `SoundRow`;
    kind      — род шума для слуха тел (NoiseSource без None);
    radius_m  — радиус, м, > 0;
    life_ms   — жизнь шума, мс, 1..65535;
    severity  — тяжесть, 0..kNoiseSeverityMax;
    file      — дубли звука через пробел, путь от data/sounds/ (`[a-z0-9_]` и `/`,
                `.wav`), до kSoundTakeMax = 4 (договор сдачи — 2–3 дубля, четвёртый —
                запас); голос берёт один дубль на раз; пусто —
                звучит синтез строки; нет файла на диске — отказ генерации;
    f0_hz     — основная частота, Гц, > 0;
    partials  — обертоны через пробел, `кратность:вес:спад_мс`, до
                kSoundPartialMax; пусто — звук из одного шума;
    glide     — во сколько раз частота уйдёт к концу звука (1 — стоит), > 0;
    noise     — СКЗ белого шума, >= 0 (0 — без шума);
    noise_decay_ms — спад шума, мс, > 0 при noise > 0;
    len_ms    — длина звука, мс, 1..65535;
    note      — довод строки (не читается).

    python tools/gen_sound_table.py
"""
import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "sounds.csv")
NOISE_H = os.path.join(REPO, "src", "game", "noise.h")
SOUND_DIR = os.path.join(REPO, "data", "sounds")
OUT_PATH = os.path.join(REPO, "src", "game", "sound_table.h")
COLUMNS = ["id", "kind", "radius_m", "life_ms", "severity", "file", "f0_hz", "partials",
           "glide", "noise", "noise_decay_ms", "len_ms", "note"]
PARTIAL_MAX = 8
TAKE_MAX = 4
AUDIBLE_TOP_HZ = 20000.0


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
    if len(out) > TAKE_MAX:
        die("%s: %d takes, kSoundTakeMax is %d" % (rid, len(out), TAKE_MAX))
    return out


def main():
    text = open(NOISE_H, encoding="utf-8").read()
    kinds = noise_kinds(text)
    m = re.search(r"kNoiseSeverityMax\s*=\s*(\d+)", text)
    if not m:
        die("kNoiseSeverityMax not found in %s" % NOISE_H)
    sev_max = int(m.group(1))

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
            radius = float(r["radius_m"])
            life = int(r["life_ms"])
            sev = int(r["severity"])
        except ValueError:
            die("%s: radius_m, life_ms, severity must be numbers" % rid)
        if not radius > 0.0:
            die("%s: radius_m %r must be > 0" % (rid, radius))
        if not 1 <= life <= 65535:
            die("%s: life_ms %d outside 1..65535 (u16)" % (rid, life))
        if not 0 <= sev <= sev_max:
            die("%s: severity %d outside 0..%d" % (rid, sev, sev_max))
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
        partials = parse_partials(rid, r["partials"], f0, glide)
        if not partials and noise == 0.0:
            die("%s: no partials and no noise — the row is silent" % rid)
        timbre = (fnum(f0), fnum(glide), fnum(noise), fnum(ndecay), length, partials)
        out.append((rid, camel(rid), kind, kinds[kind], repr(radius), life, sev,
                    r["note"].strip().replace("*/", "* /"), timbre, takes))
    if len(out) >= 255:
        die("%d rows do not fit the u8 row of Noise (255 is the sentinel)" % len(out))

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
""" % (len(out), PARTIAL_MAX, TAKE_MAX))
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
    float radius;
    std::uint16_t lifeMs;
    std::uint8_t severity;
    std::uint8_t kind;
    std::uint8_t takeCount;
    const char* take[kSoundTakeMax];
    float f0Hz;
    float glide;
    float noiseRms;
    float noiseDecayMs;
    std::uint16_t lenMs;
    std::uint8_t partialCount;
    SoundPartial partial[kSoundPartialMax];
};

inline constexpr SoundDef kSoundDefs[kSoundCount] = {
""")
        for (rid, _, kind, kidx, radius, life, sev, note, timbre, takes) in out:
            f0, glide, noise, ndecay, length, partials = timbre
            plist = ", ".join("{%s, %s, %s}" % (fnum(m), fnum(w), fnum(d))
                              for (m, w, d) in partials)
            tlist = ", ".join("\"%s\"" % t for t in takes)
            fh.write("    // %s: %s\n" % (kind, note))
            fh.write("    {\"%s\", %sf, %du, %du, %du, %du, {%s}, %s, %s, %s, %s, %du, %du, {%s}},\n"
                     % (rid, radius, life, sev, kidx, len(takes), tlist, f0, glide, noise,
                        ndecay, length, len(partials), plist))
        fh.write("""};

inline const SoundDef& sound_def(SoundRow r) {
    return kSoundDefs[static_cast<std::size_t>(r) < kSoundCount
                          ? static_cast<std::size_t>(r)
                          : 0u];
}

} // namespace giga::game
""")
    sys.stderr.write("gen_sound_table: wrote %d sounds to %s\n" % (len(out), OUT_PATH))


if __name__ == "__main__":
    main()
