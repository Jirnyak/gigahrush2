# Отчёт слота D2 · волна 1 · `data/speech_lines.csv` (GH2-0347..0370)

Слот прочитал `D2_speech_lines.md` и обязательный канон (`AGENTS.md`, `Docs/00_CORE_LAW_READ_FIRST.md`,
`Docs/PROMT_DOLBEZHKI_GH2_COMPACT.md`, `00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md` §3, строки тикетов
шарда 02). Эксклюзивный скоуп соблюдён: правки только `data/speech_lines.csv` + производное генератора.

## Вердикт: ВСЕ ТИКЕТЫ ALREADY_DONE — закрыты коммитами в `origin/main`

Проверка независимая, на свежем `git fetch origin main` (HEAD локали = origin/main):
`git merge-base --is-ancestor <sha> origin/main` — все пять коммитов в main.

| Тикеты | Вердикт | SHA | Доказательство [файл:строка] |
|---|---|---|---|
| GH2-0347..0350 | ALREADY_DONE | `4d27713` | `data/speech_lines.csv:909` (COMBAT,LIQUIDATORS), `:921` (CULTISTS), `:933` (SCIENTISTS), `:945` (WILD) — COMBAT по 12+ на каждую фракцию |
| GH2-0351..0354 | ALREADY_DONE | `44ec6a5` | `data/speech_lines.csv:953` (FOG,CITIZENS), `:968` (FOG,CULTISTS), `:970` (FOG,WILD), `:1057` (AFTER,WILD) |
| GH2-0355..0359 | ALREADY_DONE | `6cac50e` | `data/speech_lines.csv:1066` (AMBIENT,CITIZENS, псевдолифт) |
| GH2-0360..0366 | ALREADY_DONE | `28acd0f` | `data/speech_lines.csv:1162` (SOCIAL,CITIZENS) |
| GH2-0367..0370 | ALREADY_DONE | `8b5c9a8` | аудиты: сводные числа ниже |

## Свежая верификация на HEAD (этот отчёт, числа ЗАМЕРЕНА заново)

База: 1215 строк файла (1214 строки данных, шапка заперта), база волны — 921 → +293 реплики.

- **GH2-0367 (байты):** max длина `text_ru` ≤ 140 байт UTF-8 — строк > 140 B: **0** (скрипт по всему файлу).
- **GH2-0368 (дубли):** точных дублей **0**, дублей без учёта регистра/пробелов **0**.
- **GH2-0369 (привязки/мета):** самопривязок «я здесь/я сейчас в котельной/оранжерее/базаре» — **0**;
  цифр-символов в репликах — **0** (гейт генератора), мета-жаргона HP/XP/FPS — **0**; блэклисты тона
  (markov.md) и internal-reveal (`seed/toroid/128/voxel`…) — **0**. Упоминания котельной как чужого
  места и слухи вида «водолазы с третьего» (`data/speech_lines.csv:606,612,629,635,642,677,710`) —
  слух о другом этаже, а не самопривязка говорящего; «уместно на любом этаже» соблюдено.
- **GH2-0370 (матрица 8×5):** ситуации AMBIENT/FEAR/COMBAT/HIDE/FOG/AFTER/SOCIAL/WORK × 5 фракций —
  минимальная ячейка = **12** (FOG/AFTER/WORK — ровно 12 у всех фракций, FEAR — 12 у CULTISTS/
  SCIENTISTS/WILD, COMBAT — 23..28). Целевой порог `min_cell >= 12` выполнен.
- **`tables_fresh`:** `python tools/gen_speech_table.py` ×2 — sha256 совпал:
  `src/game/speech_table.cpp` `e0044e4d…35422`, `src/game/speech_count.h` `4367f8aa…b3fd`;
  `git status --short` после прогона пустой — сгенерированные файлы в main свежи относительно CSV.
- `core_lock` (шапка `data/speech_lines.csv`): хэш шапки в `tools/core_lock.txt` не менялся, шапка
  нетронута во всех пяти коммитах.

## NOTES

- Отчётный файл `wave1_D2.md` по слоту отсутствовал — создан этим коммитом (единственная правка;
  CSV и генераты не трогаются, дерево чистое).
- Статусные колонки тикетов в `02_SHARD_..._250_TASKS.md` (OPEN → DONE) — не тронуты: вне
  эксклюзивного скоупа слота, флип статусов — за оркестратором.
