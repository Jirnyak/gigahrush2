# NEON-60C: Баланс тварей и палитра читаемости силуэтов (Волна 4D)

Дата: 2026-12-17. Роль: NEON-60 + финишная приёмка L1.
Область правок: `data/mobs.csv`, `data/faction_gamut.csv`, `data/palette_sets.csv`, `src/game/mob_table.cpp`, `shaders/look_palette.glsl`.

## 1. Итоги волны (ДО → ПОСЛЕ)

| Контур | ДО | ПОСЛЕ | Сводка проверки |
|---|---|---|---|
| `data/mobs.csv` (68 мобов) | `BETONNIK` `1000` HP-губка; слаймы и архивники били базовым `maul`; стаи `8..16`; просадка `ё` в именах | `BETONNIK` `480` HP / `48` dmg / `2.10s`; 11 мобов переведены на `maul_slime`/`maul_clause`/`shot_clause`; пачки `6..12`; 14 имён приведены к норме `ё` | `tools/gen_mob_table.py` ×2 SHA-256 идентично, `mob_table.cpp` `/W4 /WX` EXIT 0 |
| `data/faction_gamut.csv` (30 правил) | `Scientists` `v_hi=0.90` (пересвет под ДРЛ); тёмная обувь/штаны `v_lo=0.15..0.19` (провал в грязь); `Cultists` пересекались по цвету | `Scientists` `v_hi=0.81`; нижние `v_lo=0.24..0.26`; `Cultists` уведены в тёмно-бордовый `0.86..0.97` с пепельным капюшоном; `accent` `Liquidators`/`Own` зажаты до `0.81` | `tools/gen_look_table.py` ×2 SHA-256 (`shaders/look_palette.glsl`), пины `test_appearance_matches_generator` не задеты |
| `data/palette_sets.csv` | Чернейшие волосы `(30,26,24)` тонули в тени (`HAIR_SET 0`) | Порог `hair,0` поднят до `(50,45,42)`, `eyes,0` до `(78,56,42)` для читаемости в полумраке | Вошло в генерацию `shaders/look_palette.glsl` |

## 2. Баланс 68 тварей (`data/mobs.csv`)

1. Убраны душные пулевые губки без тактической отдачи: `BETONNIK` снижен с `1000` до `480` HP, но получил удар `42 → 48`, шаг `2.4 → 2.10s` и дистанцию `3.0 м`; `SCULPTURE` снижена с `250` HP / `58` урона до `215` HP / `44` урона (`1.40s` цикл, `5.60 м/с`).
2. Системные атаки вместо пустого `maul`:
   - Архивные враги `PECHATEED`, `PARAGRAPH` и `PROTOKOLNIK` переведены на `maul_clause` и `shot_clause` (реальное наложение сбоя прицела `clause_scatter` по `data/actions.csv`).
   - Слизневые и споровые враги (`SLIMEVIK`, `OLGOY`, `VODYANOY_KOSHMAR`, `CHERNOSLIZ`, `HEAD_SLUG`, `SLIME_WOMAN`, `GNILUSHKA`, `SPORE_CARPET`) переведены на `maul_slime` и `spit_slime` (эффект `black_slime`).
3. Среда боя: уменьшены спам-стаи `KRYSNOZHKA` и `POMOYNY_ROY` с `8..16` до `6..12`, ускорена реакция стрелков (`EYE`, `IDOL`, `CREATOR`, `ROBOT`, `KANTSELYARSKIY_IDOL`, `TRUBNYY_AVTOMAT`), исправлено написание 14 имён мобов с `ё` и строчной второй частью.

## 3. Калибровка палитр под `prop.frag`

В `data/faction_gamut.csv` и `data/palette_sets.csv` выдержан диапазон `gamma 2.2` без ухода в кислоту сверху и в чёрное месиво снизу: `top` у `Scientists` ограничен сверху `0.81`, яркие повязки `Liquidators`/`Own` зажаты до `0.81`, тёмная обувь и штаны подняты до `0.24..0.28`. Поиск по `tests/suite_props_game.inl:490` подтвердил, что золотой тест `test_appearance_matches_generator` проверяет только слои из `look_rules.csv`, не затрагивая RGB-палитру.

## 4. Верификация

- `python tools/gen_mob_table.py` (×2): побайтный SHA-256 `src/game/mob_table.cpp` (`16096b01968d0446...`) и `src/game/mob_kind.h` (`0778b4ae4f9584e4...`).
- `python tools/gen_look_table.py` (×2): побайтный SHA-256 `shaders/look_palette.glsl` (`9bd71b3eee46f3c2...`).
- `cl.exe /Zs /W4 /WX src/game/mob_table.cpp`: `EXIT 0`.
- `check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS`; `check_csv_columns.cmake`: `GIGA_CSV_COLUMNS=PASS`.
