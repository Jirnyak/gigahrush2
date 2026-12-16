# ВОЛНА 1 · СЛОТ Q7 (core-rfc-b) — СВОДНЫЙ ОТЧЁТ · GH2-0990..0997

**Слот:** Q7 · **Режим:** READ-ONLY / CORE-RFC · **База:** `origin/main` `856e88a` (2026-12-16)
**Правок в `src/`, `data/`, `tools/`, `tests/`: 0.** Все изменения — только отчёты в
`Docs/swarm_50plus_backlog/reports/wave1_Q7_*.md`.

## Сдача по тикетам

| TICKET | FILES | VERIFIED | NOTES |
|---|---|---|---|
| GH2-0990 | `reports/wave1_Q7_rfc_15_win32_fatal_messagebox.md` | Греп `SDL_ShowSimpleMessageBox` в `src/` = **0**; 10 фатальных `return 1` — `main.cpp:357,371,392,404,423,445,460,479,520,846`; `GIGA_WIN32_SUBSYSTEM` default ON (`GigaPackaging.cmake:18-19,71-76`) | RFC 15: молчаливые вылеты при `/SUBSYSTEM:WINDOWS`; рекомендация — `SDL_ShowSimpleMessageBox` |
| GH2-0991 | `reports/wave1_Q7_rfc_16_conv_max_options.md` | Компиляция зонда: `sizeof(ConvState)=20 Б` (не зависит от константы), `sizeof(ConvOption)=16 Б`, 16→24 = **+128 Б × 3 места** (`app_console_cmds.cpp:105,997`, `app_ui_dispatch.cpp:1597`) | RFC 16: рекомендация — иерархия узлов контент-слотом; константу поднимать только поименованной строкой данных |
| GH2-0992 | `reports/wave1_Q7_rfc_17_canstep_rubble_traversal.md` | `kStepRise = 0.26 м` = 1 субвоксель (`physics.cpp:227`, `physics.h:37`, `types.h:14,20`); `canStep ⇐ grounded` (`physics.cpp:494,575`); прыжок — только игрок (`player_command.cpp:31`) | RFC 17: 3 случая застревания (2+ атома = стена; мигающий grounded на лавинной осыпи; NPC без прыжка); правка — каскадный подъём, класс core |
| GH2-0993 | `reports/wave1_Q7_rfc_18_throw_decoy_and_canister_impact.md` | Издателей `NoiseSource::Decoy` = **0**; ranged-строк для `noise_can` = **0** (`weapons_ranged.csv`); explosive-фильтр `combat.cpp:1559`; канистры — только пропы (`props.csv:40-43`) | RFC 18: механика приманки/канистр — 5 готовых частей, 3 разрыва; порог `can_clatter` ref_j=5 Дж ≈ 5.0 м/с для 0.4 кг |
| GH2-0994 | `reports/wave1_Q7_rfc_19_medium_sim_transitions_budget.md` | `transitions.csv` = 174 правила → `kTrKind[182]` в `material_surface.glsl:1675`; 85 материалов с правилами; max у `acid` = 14; потолок генератора 64/материал; `always`-правил = 2 | RFC 19: цена локальна по материалу (линейна), глобальной деградации нет; GPU-замер RTX — протоколом на машине владельца |
| GH2-0995 | `reports/wave1_Q7_rfc_20_put_atom_hotpath_profile.md` | Прогон `game_test` 297.9 c: `[floor]` generated 500–708 мс (полный этаж, песочница), 56–75 мс (лёгкие фазы); употребление слов: везде доминирует `put_bits`, `put_atom` ≤ 7 мест/модуль | RFC 20: узкое место — `settle_sub_page` (скан 512 бит) + `medium_recount` на КАЖДЫЙ атом (`destruct.cpp:740-747`); оптимизация внутри слова (ранний выход осадки) |
| GH2-0996 | `reports/wave1_Q7_rfc_21_npc_armour_corpse_loot.md` | Сокеты формы Humanoid — только руки (`prop_form_table.h:71-80`, `kMaxFormSockets=2`); `drop_dead_hands` роняет только слоты с сокетом (`loot.cpp:102`); `w_wear=0` у citizens/liquidators (`loot_profiles.csv:2-3`) | RFC 21: броня/маска не падают на пол — только в контейнер трупа (`combat.cpp:217-229,305-347`); рекомендация — доворот формы до ролей S28.7, слово владельца |
| GH2-0997 | `reports/wave1_Q7_rfc_22_mob_3d_silhouettes_integration.md` | Репо-факты: `kAtlasLayers=145` (`body_mesh_table.h:128`), `looks.csv` 45 строк → **55/145** с пакетом мобов; `mob_spawn.cpp:171-172` — красные боксы подтверждены. Staged-пакет (`%TEMP%\gh2_mob_silhouettes_staged`) из Linux-песочницы НЕ верифицируем | RFC 22: чеклист интеграции из 6 шагов; верификация пакета и `--apply` — на Windows-машине владельца |

## P0-находки по ходу (вне тикетов, требуют хозяина)

1. **`origin/main` НЕ СОБИРАЕТСЯ: в `856e88a` закоммичен незарешённый merge.**
   `src/game/program_table.h` содержит 11 пар конфликт-маркеров `<<<<<<< HEAD …
   >>>>>>> origin/swarm/programs-all` (коммит `7c58da9` «Merge swarm/programs-all:
   GH2-0856..0879»). Любая единица, включающая `program_table.h` (через
   `conversation.h` — почти вся `giga_game` и оболочка), не компилируется.
   Правильная сторона определяется CSV: `data/programs.csv` = 10 программ / 5
   модулей; регенерация `python3 tools/gen_program_table.py` в scratch-копии
   даёт согласованное дерево (`kProgramCount = 10`). Чинить — коммитом
   регенерации у хозяина ядра (файл сгенерированный, класс core).
2. **Красный `game_test` на содержимом main: 82112 checks, 21 failures** (пин
   CMakeLists ждёт `84066 checks, 0 failures`). Main не собирался — фейлов
   никто не видел. Группы с `[файл:строка]`:
   - **10 × `suite_antourage.inl`** — `pipeMatCells == 0` (строки 166, 581) и
     плотность ветвления (552). Причина: `src/game/floors/padic/padic_gen.cpp:751-752`
     пишет материю `pipe_metal` в верхний слой клетки (`wz=7`) — слияние
     `fb895d9` (Merge swarm/src-game-floors-padic) нарушило закон антуража
     «антураж не пишет клетки материи» на 8 ярусах.
   - **6 × `suite_perceive.inl:1082-1097`** — `Borshchevik` потерял
     `AiFlag::Immobile`: `tools/gen_mob_table.py:141-143` выводит флаг из
     `speed_mps == 0`, а коммит `6955dae` (GH2-0463) поднял скорость
     BORSHCHEVIK 0 → 0.35 м/с — флаг ушёл молча (следом `!w.claimed`,
     `claimSight == 0`, сентинелы скорости). Тот же коммит тронул
     BLOOD_PLANT — проверить её пины тоже.
   - **3 × `suite_saveload.inl:1896,2238,2265`** — roundtrip twin: вода/уровень
     среды и память страниц (`mats.bytes() - table < onePage`) не совпадают.
   - **2 × `cat.claimed(10) == nullptr`** (`suite_floorcatalog.inl:52`,
     `suite_floor_modules.inl:296`) — пин «этаж 10 свободен» устарел против
     слитых новых этажей (laundry, vent_tower уже в `src/game/floors/`).
3. **Портируемость (Linux/GCC 14):** `src/game/samosbor.cpp:328` —
   `std::min(uint64_t, unsigned long long)` не собирается (uint64_t = unsigned
   long на LP64/GCC); `src/app/settings_ui.h:63` — повторное объявление члена
   `watchMode`; `src/app/app_debug_overlay.cpp:124` — `VramBudgetInfo` не в
   scope. На MSVC/Clang-Apple собирается — третий компилятор станет гейтом
   только с Linux-CI. Слот в репо не правил; замеры сделаны в scratch-копии
   с двумя механическими дельтами (регенерация `program_table.py` по CSV +
   `std::min<std::uint64_t>`), обе перечислены здесь.

## Ограничения среды

Слот работает в Linux-песочнице без GPU (нет RTX 3060, нет Windows `%TEMP%`).
Собранное из этого: CPU-замеры (`game_test`, генерация этажей), компиляция
зондов, статический разбор. НЕ сделанное отсюда: `[gpu-shot]`/`--prof` тайминги
GH2-0994, живое воспроизведение застреваний GH2-0992 и верификация staged-пакета
GH2-0997 — для каждого в RFC дан протокол на машину владельца. Ни одна часть
отчёта не повторяет чужой замер как свой.

## Коммиты

- `ec3305f` feat(swarm/Q7): GH2-0990,0991,0993,0996,0997 (пачка 1, пуш в main)
- финальный: GH2-0992,0994,0995 + этот сводный отчёт (пачка 2)
