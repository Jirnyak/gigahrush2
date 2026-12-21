# СТОЛБЕЦ CSV БЕЗ ЧИТАТЕЛЯ — КАК ЧИСЛО, А НЕ КАК ДОГАДКА.
#
# Четвёртый текстовый гейт того же вида, что check_source_rules / check_wired /
# check_tables_fresh: компилятора не требует, живёт на голом раннере, гоняется
# ctest'ом как `csv_columns`.
#
# ---------------------------------------------------------------------------
# ЗАЧЕМ. ОПАСНО НЕ ТО, ЧТО СТОЛБЕЦ ЛЕЖИТ — ОПАСНО, ЧТО ОН ВЫГЛЯДИТ ЖИВЫМ
# ---------------------------------------------------------------------------
# `data/items.csv` несёт 44 столбца (`data/monster_traits.csv` снесён 2026-12-05). Часть из них
# доходит до игры, часть не читается никем, и до этого дня разница была видна
# ТОЛЬКО грепом по потребителям. Цена такой невидимости названа дважды числом:
#
#   * spec 17 §2.3 писал «14 мёртвых столбцов» прозой — и к 2026-09-30 врал в
#     СЕМИ местах из четырнадцати. Четыре столбца, объявленных мёртвыми, давно
#     ожили (`durability` → полоска износа и починка, `desc_ru` → карточка
#     предмета, `craft_station`/`craft_tier` → гейт верстака и тира), а три
#     мёртвых числились живыми (`spawn_count_max`, `use_b`, `ammo_id`; про
#     последний спека прямо говорила «его читает gen_ranged_table.py», а тот
#     читает `ammo_item` из `data/weapons_ranged.csv` и в items.csv за этим
#     столбцом не ходит НИ РАЗУ). Число «14» при этом случайно осталось похожим
#     на правду — и именно поэтому прозе нельзя верить: она сходится в сумме и
#     расходится в каждом слагаемом.
#   * семь столбцов `monster_traits.csv` стали write-only 2026-09-30, когда снос
#     мёртвого груза убрал их читателей (`trait_move_mult`, `trait_damage_mult`,
#     `trait_incoming_mult`, `trait_takes_bait`, `trait_allows_wet_spawn`). Данные
#     остались авторскими и ценными, но с того дня ПИШУТСЯ И НЕ ЧИТАЮТСЯ, и
#     узнать это можно было только прочитав §83.
#
# Решение владельца 2026-09-30: **гейт, а не удаление.** Столбец CSV не код —
# цена хранения нулевая, а цена ошибочного удаления это выброшенная работа
# человека. `spec 17 §6` («пометить — да, удалить — нет») остаётся в силе и с
# этого дня получает исполнителя.
#
# ---------------------------------------------------------------------------
# ЧТО ЗДЕСЬ ОБЪЯВЛЕНО, А ЧТО ИЗМЕРЕНО — И ПОЧЕМУ ИМЕННО ТАК
# ---------------------------------------------------------------------------
# `GIGA_CSV_COLUMNS` ниже — ОБЪЯВЛЕНИЕ судьбы каждого столбца. Гейт его не
# повторяет, а ПРОВЕРЯЕТ, и в обе стороны: живой обязан иметь читателя, мёртвый
# обязан не иметь. Это ровно та форма, из-за которой заявка не может обогнать
# код: расхождение объявления с деревом роняет прогон, а не живёт абзацем.
#
# Почему не «вывести всё автоматически, без списка»: у столбца CSV и у поля
# структуры РАЗНЫЕ имена, и переименование делает генератор (`spawn_w_milli` →
# `spawnWeight`, `wet_move` → `wetMoveX100`, `flicker` → `flickerProfile`). Греп
# по имени столбца не найдёт ни одного читателя и объявит мёртвым ВСЁ — это и
# есть та ошибка, которой сессия 2026-09-30 завысила инвентарь мёртвого кода
# примерно впятеро. Соглашение об имени (snake→camel) тоже не годится:
# `flicker` → `flickerProfile` и `wet_regen_hps` → `wetRegenMilliHps` его
# ломают, а гейт, у которого население задано соглашением об имени, — это гейт с
# известным слепым пятном (`wired`, 5.6% покрытия, §82.7).
#
# Поэтому связь «столбец → символ» написана руками ОДИН раз, а всё остальное
# измеряется. Соврать этому списку нельзя: каждая его строка судится и население
# судится тоже (пункты 1–5 ниже).
#
# ВЕРДИКТЫ:
#   LIVE:<символ>       столбец доходит до игры. Символ обязан иметь хотя бы один
#                       ЧИТАТЕЛЬ в `src/` — строку не-комментарий, не-объявление,
#                       не с нулевой колонки, в НЕсгенерированном файле.
#   WRITEONLY:<поле>    генератор столбец читает и кладёт в таблицу, а из таблицы
#                       его не читает никто. Поле обязано иметь НОЛЬ читателей.
#   DEAD:<причина>      столбца нет ни в одном генераторе и ни в одном файле
#                       `src/`: авторские данные, ждущие своей системы.
#   GEN:<причина>       столбец работает ВНУТРИ генератора — ключ, сверка,
#                       провенанс. Обязан встречаться в `tools/gen_*.py`
#                       закавыченным. Самый слабый класс, и это сказано вслух:
#                       до C++ такой столбец не доходит, и гейт за ним не следит
#                       дальше питона.
#
# ГРАНИЦА ЧЕСТНОСТИ, названная здесь, чтобы PASS не читался как «всё проверено»:
# читатель ищется на ОДИН ХОП, как у `wired`. Поле, которое читает только
# мёртвая функция, для этого гейта выглядит живым — ровно так `wetMoveX100`
# выглядел живым, пока `trait_move_mult` не снесли. Лечение то же, что у
# `wired`: символ в строке LIVE выбирается ритуалом так, чтобы его читатель был
# ЖИВЫМ вызовом (поэтому для мокрой регенерации в строке стоит
# `trait_wet_regen_hps`, а не `wetRegenMilliHps`) — и снос любого звена цепочки
# роняет гейт, потому что у объявленного символа исчезает читатель.
#
# ВТОРАЯ ГРАНИЦА, найденная МУТАЦИЕЙ этого же гейта 2026-09-30 и поэтому
# записанная числом строки, а не общими словами: имя столбца или поля, стоящее в
# строке С НУЛЕВОЙ КОЛОНКИ, читателем не считается. Так устроен дискриминатор
# «определение не имеет отступа, вызов имеет» — он перенесён из
# `check_wired.cmake`, где закрывает дыру «своё определение сошло за вызов». Цена
# известна: первая мутация «подключить мёртвый столбец из C++» была написана как
# функция с нулевой колонки, и гейт СПРАВЕДЛИВО промолчал. Опасная сторона у
# этой границы одна — мёртвый столбец, оживлённый кодом без отступа, то есть
# объявлением, а объявление и есть не-чтение. Мутация с отступом ловится
# (проверено: `(void)science_value;` внутри живой функции → красный).
#
# ХРАПОВИК — ТОЧНОЕ ЧИСЛО, не пол (выбор владельца 2026-09-30). `dead=` и
# `writeonly=` пинятся в CMakeLists.txt точными числами, в отличие от
# `source_rules`/`wired`, где пол выбран сознательно. Разница обоснована:
# столбцов CSV немного и они НЕ плодятся от каждого нового `.cpp`, поэтому
# конфликта слияния на каждый файл здесь не возникает, а «подключили столбец и
# никто не заметил» точное число ловит, а пол — нет.
#
# Run standalone:  cmake -P tools/check_csv_columns.cmake
cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED GIGA_ROOT)
    get_filename_component(GIGA_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

# ---------------------------------------------------------------------------
# НАСЕЛЕНИЕ: какие CSV под гейтом, и почему остальные — нет
# ---------------------------------------------------------------------------
# Два файла, оба названные долгом (spec 17 §4.1 и problems.md §83.5 долг 1).
# Остальные тринадцать НЕ покрыты, и это записано списком, а не умолчанием:
# новый `data/*.csv`, не попавший ни в один из двух списков, роняет гейт. То
# есть покрытие здесь — ЧИСЛО (`covered=2/15`), а не самоощущение. Знаменатель
# поехал 17 -> 15 в волне сноса 2026-11-08 (ушли `economy.csv` и `quests.csv`),
# и это ровно то, чего от числа и ждут: оно следит за составом каталога.
#
# Почему не все пятнадцать сразу: связь «столбец → символ» пишется ритуалом
# поштучно (посмотреть глазами на каждого кандидата в читатели и дойти по
# цепочке вверх до тика, кадра, UI или консоли), и на 62 столбца этих двух
# файлов ушла сессия. Список из 200 строк, написанный на глазок, был бы ровно
# тем документом, которому можно соврать, — от него этот гейт и отказывается.
set(GIGA_CSV_COVERED
    "items.csv"
    # `actions.csv` (CANON S22) разобран ритуалом СРАЗУ, тем же коммитом, что
    # родился, и это дешевле, чем потом: у таблицы четыре столбца, и каждый
    # заведён под уже существующего читателя. Именно этот гейт и решил, какими
    # столбцами таблица НЕ обзаводится: `occupy`, `move_mult_e3`, `dur_ticks` и
    # `apply_ticks` были бы мёртвыми (у всех шести сегодняшних действий длину
    # назначает строка носителя, а множитель движения был бы тождеством), и
    # приедут вместе со своими читателями.
    "actions.csv"
    "prop_forms.csv"
    # `loadouts.csv` (закон снаряжения, владелец 2026-11-30) разобран тем же
    # коммитом, что родился: каждый столбец заведён под читателя ядра выдачи
    # `loot_roll`/`loot_profile_pick` ([game/loot_roll.cpp]); переименована в
    # `loot_profiles.csv` 2026-12-02 — общая таблица профилей выдачи (S34 п.7).
    "loot_profiles.csv"
    # `lights.csv` (CANON S32 П4а, 2026-12-01) разобран тем же коммитом, что родился:
    # строки точечных/конусных источников света (цвет/радиус/интенсивность/конус/мерцание).
    "lights.csv"
    # `interactables.csv` и `props.csv` (CANON S32 П4б-г, 2026-12-01): смысл
    # (подсказка, глаголы, крафт-станция, поза) вынесен в interactables.csv,
    # в props.csv остались только колонки модели (и ВВ до «всё — материя»).
    "interactables.csv"
    "props.csv"
    # `silhouettes.csv` (И5б-2, 2026-12-01) разобран тем же коммитом, что родился:
    # силуэт модели — план тела и «кто носит» (пол записи). Читатели — проход
    # позы `body_parts_step` (план) и `silhouette_for_sex` (пол).
    "silhouettes.csv"
    # `look_rules.csv` (И5в+г, 2026-12-01) — «кто что носит», разобран тем же
    # коммитом: каждый столбец читает выбор вида `appearance_of` (pick).
    "look_rules.csv"
    # `effects.csv` (CANON S29, S34 З4, 2026-12-03) разобран тем же коммитом, что
    # родился: каждый столбец читает дверь эффекта ([game/effect.cpp]) или HUD.
    "effects.csv"
    "attributes.csv"
    "attr_laws.csv"
    # `perks.csv` (CANON S34 Б8, З5, 2026-12-03) — тем же коммитом: столбцы читают
    # свёртка величины, законы перка в rpg и консоль.
    "perks.csv"
    "conditions.csv"
    "quests.csv"
    "containers.csv"
    "craft_axes.csv"
    "dialogue_nodes.csv"
    "dialogue_answers.csv"
    "dialogue_entries.csv"
    "programs.csv"
    "program_dice.csv"
    "program_tape_decrypt.csv"
    "program_signal_tuner.csv"
    "program_valve_balance.csv"
    "floors.csv"
    "sounds.csv"
    "sound_cues.csv"
    "anomalies.csv"
    "design_plan.csv"
    "personas.csv"
    "poses.csv"
    "names.csv"
    "factions.csv"
    "faction_relations.csv"
    "brain_shares.csv"
)
set(GIGA_CSV_UNCOVERED
    "craft_recipes.csv"
    # `economy.csv` (ставки вклада и кредита по бандам) СНЕСЁН 2026-11-08 вместе
    # с пад-банком — «легаси, ядро должно быть чистым» (решение владельца). Строка
    # умирает ТЕМ ЖЕ коммитом, что и файл: иначе сработает «ФАНТОМ CSV» ниже —
    # файл объявлен в покрытии, а его нет.
    "materials.csv"
    "mobs.csv"
    "particles.csv"
    "speech_lines.csv"
    # `speech_verbs.csv` — мост «глагол фразы → ситуация строк реплик» для заглушки дороги текста:
    # его читает только генератор таблицы реплик, символа-читателя в src/ нет — непокрыта честно.
    "speech_verbs.csv"
    "textures.csv"
    # `transitions.csv` (таблица переходов «материал → материал при условии»,
    # CANON S16, владелец 2026-12-01) — как `materials.csv`: её столбцы читает
    # генератор gen_material_table.py и везёт в GLSL автомата, у столбца нет
    # символа-читателя в src/ — непокрыта честно.
    "transitions.csv"
    "verbs.csv"
    # `palette_sets.csv` и `faction_gamut.csv` (И5в+г, 2026-12-01) — как
    # `materials.csv`: их столбцы генератор gen_look_table.py везёт в GLSL
    # (shaders/look_palette.glsl), читателя-символа в src/ нет — непокрыты честно.
    "palette_sets.csv"
    "faction_gamut.csv"
    "weapons_melee.csv"
    "weapons_ranged.csv"
    # `triggers.csv` (Б27, PR #25) и
    # `brains.csv` (до 2026-12-20 — `modules.csv`, Б28 эт. 1, PR #31) слились без разбора ритуалом — на
    # 2026-12-16 гейт на main красный именно на них (заметка ветки Б6).
    # Объявлены непокрытыми: полный разбор столбцов — дело своих систем
    # (триггеры, мозги), не носителей действий.
    "triggers.csv"
    "brains.csv"
    # `bloknet_grammar.csv` — контент без генератора и читателя, ждёт модуля программы
    # «Хрущнет»; вердикт DEAD невыразим: имена id/slot/board/weight/text_ru/note есть в других генераторах и в коде.
    "bloknet_grammar.csv"
    # `speech_grammar.csv` — клаузы речи без генератора и читателя: сборщик реплик в C++ снесён,
    # дорога текста одна — строка таблицы реплик по фразе; таблица — контент, ждёт ядра текста.
    "speech_grammar.csv"
)

# ---------------------------------------------------------------------------
# ОБЪЯВЛЕНИЕ СУДЬБЫ КАЖДОГО СТОЛБЦА
# ---------------------------------------------------------------------------
# ФОРМА СТРОКИ: `csv:столбец:ВЕРДИКТ:символ-или-причина`, и в последнем поле НЕ
# ДОЛЖНО БЫТЬ `;`. Это не стиль, а ловушка [cmake-text-gate-traps]: CMake
# склеивает аргументы `set()` через `;`, поэтому точка с запятой ВНУТРИ кавычек
# разрывает строку на два элемента списка — и храповик начинает судить обломок
# как отдельный столбец. В `check_wired.cmake` эта ловушка найдена мутацией, а
# не чтением, поэтому валидатор формы стоит здесь с первого дня.
set(GIGA_CSV_COLUMNS
    # --- data/loot_profiles.csv: 18 столбцов (закон выдачи 2026-11-30, S34) ---
    "loot_profiles.csv:id:GEN:имя строки профиля — по нему её называют моб и ящик (S34 п.7)"
    "loot_profiles.csv:faction:LIVE:.faction"
    "loot_profiles.csv:module:LIVE:.module"
    "loot_profiles.csv:share:LIVE:->share"
    "loot_profiles.csv:items_min:LIVE:.itemsMin"
    "loot_profiles.csv:items_max:LIVE:.itemsMax"
    "loot_profiles.csv:w_misc:LIVE:.catPct"
    "loot_profiles.csv:w_weapon:LIVE:.catPct"
    "loot_profiles.csv:w_food:LIVE:.catPct"
    "loot_profiles.csv:w_medicine:LIVE:.catPct"
    "loot_profiles.csv:w_ammo:LIVE:.catPct"
    "loot_profiles.csv:w_tool:LIVE:.catPct"
    "loot_profiles.csv:w_drink:LIVE:.catPct"
    "loot_profiles.csv:w_key:LIVE:.catPct"
    "loot_profiles.csv:w_note:LIVE:.catPct"
    "loot_profiles.csv:w_wear:LIVE:.wearPct"
    "loot_profiles.csv:mags_per_gun:LIVE:.magsPerGun"
    "loot_profiles.csv:cash_pct:LIVE:.cashPct"
    "loot_profiles.csv:cash_item:LIVE:.cashItem"
    "loot_profiles.csv:bank_pct:LIVE:.bankPct"
    "loot_profiles.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "containers.csv:id:GEN:имя вида — перечень ContainerKind (номер вида в файле этажа)"
    "containers.csv:interact:LIVE:.interact"
    "containers.csv:profile:LIVE:.profile"
    "containers.csv:tier:LIVE:.tier"
    "containers.csv:title_ru:LIVE:.title"
    "containers.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "sounds.csv:id:GEN:имя строки — перечислитель SoundRow, которым событие называет звук"
    "sounds.csv:kind:LIVE:snd.kind"
    "sounds.csv:level_db:LIVE:snd.levelDb"
    "sounds.csv:life_ms:LIVE:snd.lifeMs"
    "sounds.csv:file:LIVE:snd.takeCount"
    "sounds.csv:f0_hz:LIVE:snd.f0Hz"
    "sounds.csv:partials:LIVE:snd.partialCount"
    "sounds.csv:glide:LIVE:snd.glide"
    "sounds.csv:noise:LIVE:snd.noiseRms"
    "sounds.csv:noise_decay_ms:LIVE:snd.noiseDecayMs"
    "sounds.csv:len_ms:LIVE:snd.lenMs"
    "sounds.csv:pitch_var_pct:LIVE:snd.pitchVar"
    "sounds.csv:level_var_db:LIVE:snd.levelVarDb"
    "sounds.csv:ref_j:LIVE:sound_noise_energy"
    "sounds.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "sound_cues.csv:action:LIVE:kSoundCueBegin"
    "sound_cues.csv:item:LIVE:cue.itemRow"
    "sound_cues.csv:sound:LIVE:cue.sound"
    "sound_cues.csv:from:LIVE:cue.from"
    "sound_cues.csv:at_ms:LIVE:cue.atMs"
    "sound_cues.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "craft_axes.csv:id:LIVE:kCraftAxisIds"
    "craft_axes.csv:name_ru:LIVE:kCraftAxisNames"
    "craft_axes.csv:price_rub:LIVE:kCraftAxisPrice"
    "craft_axes.csv:note:GEN:вывод цены оси — комментарий строки, в код не идёт"
    # --- data/actions.csv: 12 столбцов (CANON S22 + S24, дверь Д1, М3: цена, поза, доставка, канал, эффекты)
    "effects.csv:id:LIVE:kEffectIds"
    "effects.csv:name:LIVE:kEffectNames"
    "effects.csv:quantity:LIVE:effect_factor"
    "effects.csv:op:LIVE:effect_factor"
    "effects.csv:value:LIVE:effect_factor"
    "effects.csv:dur_ms:LIVE:effect_apply"
    "effects.csv:when:LIVE:cond_holds_body"
    "effects.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "attributes.csv:id:GEN:имя атрибута — сверка порядка с enum Attr"
    "attributes.csv:ru:LIVE:kAttrRu"
    "attributes.csv:note:GEN:довод строки"
    "attr_laws.csv:id:GEN:имя величины — индекс строки матрицы"
    "attr_laws.csv:ru:LIVE:kAttrLawRu"
    "attr_laws.csv:shape:LIVE:kAttrLaws"
    "attr_laws.csv:str:LIVE:kAttrLaws"
    "attr_laws.csv:agi:LIVE:kAttrLaws"
    "attr_laws.csv:int:LIVE:kAttrLaws"
    "attr_laws.csv:cha:LIVE:kAttrLaws"
    "attr_laws.csv:wil:LIVE:kAttrLaws"
    "attr_laws.csv:end:LIVE:kAttrLaws"
    "attr_laws.csv:vit:LIVE:kAttrLaws"
    "attr_laws.csv:spd:LIVE:kAttrLaws"
    "attr_laws.csv:note:GEN:довод строки"
    "perks.csv:id:LIVE:kPerkIds"
    "perks.csv:name:LIVE:kPerkNames"
    "perks.csv:prev:LIVE:take_perk"
    "perks.csv:effects:LIVE:body_quantity"
    "perks.csv:weight:LIVE:pick_perk"
    "perks.csv:requires:LIVE:perks_allowed"
    "perks.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "conditions.csv:id:LIVE:kCondIds"
    "conditions.csv:atoms:LIVE:cond_eval"
    "conditions.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "quests.csv:id:LIVE:kQuestIds"
    "quests.csv:source:LIVE:kQuestFromNeed"
    "quests.csv:verb:LIVE:quest.what.verb"
    "quests.csv:object:LIVE:quest.what.object"
    "quests.csv:amount:LIVE:quest.what.amount"
    "quests.csv:customer:LIVE:quest.customer"
    "quests.csv:xp:LIVE:fulfilXp"
    "quests.csv:bonus:LIVE:bonusValue"
    "quests.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "dialogue_nodes.csv:id:LIVE:kDialogueIds"
    "dialogue_nodes.csv:voice:LIVE:dialogue_text"
    "dialogue_nodes.csv:show:LIVE:DialogueShow"
    "dialogue_nodes.csv:menu:LIVE:firstAnswer"
    "dialogue_nodes.csv:ru:LIVE:dialogue_text"
    "dialogue_nodes.csv:note:GEN:довод строки — остаётся в таблице"
    "dialogue_answers.csv:node:LIVE:firstAnswer"
    "dialogue_answers.csv:ru:LIVE:kDialogueAnswerText"
    "dialogue_answers.csv:cond:LIVE:anyOf"
    "dialogue_answers.csv:on:LIVE:kDialogueAnyResult"
    "dialogue_answers.csv:verb:LIVE:picked->what.verb"
    "dialogue_answers.csv:object:LIVE:picked->what.object"
    "dialogue_answers.csv:move:LIVE:program_step"
    "poses.csv:id:GEN:имя строки — перечислитель PoseId, по нему позу называют глагол и действие и предмет"
    "poses.csv:segs:LIVE:.segCount"
    "poses.csv:cycle_freq:LIVE:.cycleFreq"
    "poses.csv:motion:LIVE:.motion"
    "poses.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "anomalies.csv:id:GEN:имя строки — её номер несёт клетка поля аномалий, по нему строку называет условие"
    "anomalies.csv:mode:LIVE:kAnomalyModeMask"
    "anomalies.csv:module:LIVE:anomaly_module"
    "anomalies.csv:interact:LIVE:.interact"
    "anomalies.csv:name_ru:WRITEONLY:.nameRu"
    "anomalies.csv:effect_ru:WRITEONLY:.effectRu"
    "anomalies.csv:note:GEN:довод строки — в таблицу не идёт"
    "design_plan.csv:id:LIVE:.planSeed"
    "design_plan.csv:when:LIVE:.planWhen"
    "design_plan.csv:chance_e3:LIVE:.chanceE3"
    "design_plan.csv:floors:LIVE:.planFloor"
    "design_plan.csv:cond:LIVE:.planCond"
    "design_plan.csv:verb:LIVE:.planWhat"
    "design_plan.csv:object:LIVE:.planWhat"
    "design_plan.csv:duration_s:LIVE:.durationTicks"
    "design_plan.csv:amount:LIVE:.planWhat"
    "design_plan.csv:note:GEN:довод строки — комментарий у строки таблицы"
    "personas.csv:id:GEN:имя анкеты — по нему условие называет запись (атом persona в cond_rows.py), номер строки — номер записи пула"
    "personas.csv:name_ru:LIVE:.personaName"
    "personas.csv:surname_ru:LIVE:.personaSurname"
    "personas.csv:sex:LIVE:.personaSex"
    "personas.csv:age:LIVE:.personaAge"
    "personas.csv:floor:LIVE:.personaFloor"
    "personas.csv:faction:LIVE:.personaFaction"
    "personas.csv:brain:LIVE:.personaBrain"
    "personas.csv:level:LIVE:.personaLevel"
    "personas.csv:str:LIVE:.personaAttr"
    "personas.csv:agi:LIVE:.personaAttr"
    "personas.csv:int:LIVE:.personaAttr"
    "personas.csv:cha:LIVE:.personaAttr"
    "personas.csv:wil:LIVE:.personaAttr"
    "personas.csv:end:LIVE:.personaAttr"
    "personas.csv:vit:LIVE:.personaAttr"
    "personas.csv:spd:LIVE:.personaAttr"
    "personas.csv:perks:LIVE:.personaPerks"
    "personas.csv:bag:LIVE:.personaBag"
    "personas.csv:account:LIVE:.personaAccount"
    "personas.csv:note:GEN:довод строки — комментарий у строки таблицы"
    "programs.csv:id:LIVE:kProgramIds"
    "programs.csv:module:LIVE:kProgramModule"
    "programs.csv:seats:LIVE:kProgramSeatCount"
    "programs.csv:note:GEN:довод строки — остаётся в таблице"
    "program_dice.csv:id:LIVE:kProgramRow"
    "program_dice.csv:dice:LIVE:.dice"
    "program_dice.csv:faces:LIVE:.faces"
    "program_dice.csv:target:LIVE:.target"
    "program_tape_decrypt.csv:id:LIVE:kProgramTapeDecryptRows"
    "program_tape_decrypt.csv:bits:LIVE:.bits"
    "program_tape_decrypt.csv:moves:LIVE:.moves"
    "program_tape_decrypt.csv:scramble_lo:LIVE:.scramble_lo"
    "program_tape_decrypt.csv:scramble_hi:LIVE:.scramble_hi"
    "program_tape_decrypt.csv:stake_div:LIVE:.stake_div"
    "program_tape_decrypt.csv:note:GEN:довод строки — остаётся в таблице"
    "program_signal_tuner.csv:id:LIVE:kProgramSignalTunerRows"
    "program_signal_tuner.csv:range:LIVE:.range"
    "program_signal_tuner.csv:moves:LIVE:.moves"
    "program_signal_tuner.csv:lock_pct:LIVE:.lock_pct"
    "program_signal_tuner.csv:stake_div:LIVE:.stake_div"
    "program_signal_tuner.csv:note:GEN:довод строки — остаётся в таблице"
    "program_valve_balance.csv:id:LIVE:kProgramValveBalanceRows"
    "program_valve_balance.csv:norm_lo:LIVE:.norm_lo"
    "program_valve_balance.csv:norm_hi:LIVE:.norm_hi"
    "program_valve_balance.csv:pump_step:LIVE:.pump_step"
    "program_valve_balance.csv:link_share:LIVE:.link_share"
    "program_valve_balance.csv:depth_max:LIVE:.depth_max"
    "program_valve_balance.csv:moves:LIVE:.moves"
    "program_valve_balance.csv:stake_div:LIVE:.stake_div"
    "program_valve_balance.csv:note:GEN:довод строки — остаётся в таблице"
    "program_dice.csv:hold:LIVE:.hold"
    "program_dice.csv:guard:LIVE:.guard"
    "program_dice.csv:stake_div:LIVE:.stake_div"
    "program_dice.csv:note:GEN:довод строки — остаётся в таблице"
    "floors.csv:number:LIVE:kFloorClaims"
    "floors.csv:module:LIVE:kFloorKindNames"
    "floors.csv:start:LIVE:kStartFloorNumber"
    "floors.csv:ride_ms:LIVE:kFloorRideMs"
    "floors.csv:door:LIVE:doorMaterial"
    "floors.csv:shaft:LIVE:shaftMaterial"
    "floors.csv:population:LIVE:.population"
    "floors.csv:mix:LIVE:.mix"
    "floors.csv:tier:LIVE:->tier"
    "floors.csv:mobs:LIVE:->mobs"
    "floors.csv:value:LIVE:->value"
    "floors.csv:age_lo:LIVE:.ageLo"
    "floors.csv:age_hi:LIVE:.ageHi"
    "floors.csv:ru:LIVE:kFloorTitleRu"
    "floors.csv:note:GEN:довод строки — остаётся в таблице"
    "dialogue_answers.csv:next:LIVE:settle"
    "dialogue_answers.csv:note:GEN:довод строки — остаётся в таблице"
    "dialogue_entries.csv:verb:LIVE:conv_enter"
    "dialogue_entries.csv:cover:LIVE:kDialogueEntries"
    "dialogue_entries.csv:cond:LIVE:kDialogueEntries"
    "dialogue_entries.csv:node:LIVE:kDialogueEntries"
    "dialogue_entries.csv:note:GEN:довод строки — остаётся в таблице"
    "actions.csv:id:GEN:ключ действия — по нему кодоген делает kAct* и kActionIds"
    "actions.csv:name:LIVE:kActionNames"
    "actions.csv:slot:LIVE:kActionInHand"
    # Два столбца приехали 2026-11-08 ВМЕСТЕ СО СВОИМ ЧИТАТЕЛЕМ (S24, цикл
    # нужд) — ровно так, как обещала шапка генератора: «колонка появится с
    # первым действием, чья длина авторская ИМЕННО ЗДЕСЬ». Деяние нужды
    # носителя-оружия не имеет, поэтому длину ему назначает строка действия, а
    # глагол строки есть мост «нужда → действие» (обратный индекс kVerbAction
    # эмитится из той же колонки).
    "actions.csv:verb:LIVE:kActionVerb"
    "actions.csv:dur_ms:LIVE:kActionDurMs"
    "actions.csv:break_mask:LIVE:kActionBreakMask"
    "actions.csv:cost:LIVE:kActionCost"
    "actions.csv:pose:LIVE:kActionPose"
    "actions.csv:delivery:LIVE:kActionDelivery"
    "actions.csv:channel:LIVE:kActionChannel"
    "actions.csv:effects:LIVE:kActionEffects"
    "actions.csv:note:GEN:провенанс строки — комментарий у константы в заголовке"
    # --- data/look_rules.csv: 9 столбцов (И5в+г, 2026-12-01) ---------------
    "look_rules.csv:kind:LIVE:.ruleKind"
    "look_rules.csv:silhouette:LIVE:.ruleSilhouette"
    "look_rules.csv:name:LIVE:.ruleName"
    "look_rules.csv:faction:LIVE:.ruleFaction"
    "look_rules.csv:age_min:LIVE:.ruleAgeMin"
    "look_rules.csv:age_max:LIVE:.ruleAgeMax"
    "look_rules.csv:with:LIVE:.ruleWithHair"
    "look_rules.csv:weight:LIVE:.ruleWeight"
    "look_rules.csv:note:GEN:провенанс строки — комментарий у правила в заголовке"
    # --- data/silhouettes.csv: 4 столбца (И5б-2, 2026-12-01) ---------------
    "silhouettes.csv:silhouette:GEN:ключ силуэта — каталог assets/models/<силуэт>, сверка с looks.csv, в таблицу едет диагностическим слагом"
    "silhouettes.csv:form:LIVE:.planForm"
    "silhouettes.csv:sex:LIVE:.wearerSex"
    "silhouettes.csv:note:GEN:провенанс строки — комментарий у силуэта в заголовке"
    # --- data/prop_forms.csv: 18 столбцов (CANON S28, И1б 2026-11-25) -----
    # Разобран тем же коммитом, что получил роли и суставы (план тел: «под
    # гейт csv_columns»). Читатели — `form_rest_pose`/`form_part_joint`
    # ([game/body_pose.cpp]) и `spawn_form_segments` ([game/prop_system.cpp]),
    # оба на живом пути смерти тела. Роль ожила с походкой (И3а, 2026-11-26):
    # её читают `gait_swing_max` и `form_gait_pose` — кто машет, решает роль.
    "prop_forms.csv:form:GEN:ключ формы — по нему кодоген группирует строки и делает FormId"
    "prop_forms.csv:seg:GEN:ключ сегмента — по нему генератор разрешает ссылку parent, в таблицу едет диагностическим слагом"
    "prop_forms.csv:role:LIVE:.partRole"
    "prop_forms.csv:socket:LIVE:.socket"
    "prop_forms.csv:parent:LIVE:.parent"
    "prop_forms.csv:prim:LIVE:.prim"
    "prop_forms.csv:ox:LIVE:.ox"
    "prop_forms.csv:oy:LIVE:.oy"
    "prop_forms.csv:oz:LIVE:.oz"
    "prop_forms.csv:jx:LIVE:.jx"
    "prop_forms.csv:jy:LIVE:.jy"
    "prop_forms.csv:jz:LIVE:.jz"
    "prop_forms.csv:sx:LIVE:.sx"
    "prop_forms.csv:sy:LIVE:.sy"
    "prop_forms.csv:sz:LIVE:.sz"
    "prop_forms.csv:mass_frac:LIVE:.massFrac"
    "prop_forms.csv:rope:LIVE:.rope"
    "prop_forms.csv:mat:LIVE:.matId"
    "prop_forms.csv:note:GEN:провенанс строки — комментарий у сегмента в заголовке"
    # --- data/items.csv: 44 столбца ---------------------------------------
    "items.csv:id:GEN:ключ каталога — по нему резолвят 14 генераторов, и item_by_string из консоли"
    "items.csv:name_ru:LIVE:item_name"
    "items.csv:name_en:DEAD:локализации нет — интерфейс только на русском"
    "items.csv:category:LIVE:.category"
    "items.csv:value:LIVE:.value"
    "items.csv:stack_max:LIVE:.stackMax"
    # ПОДКЛЮЧЁН 2026-09-30, был мёртвым: 161 строка из 443 несёт объявленный
    # стак, и генератор теперь роняет генерацию при расхождении со stack_max.
    # Столбец существовал ровно для этой сверки (spec 17 §5) и не выполнял её.
    "items.csv:stack_declared:GEN:сверка с stack_max в gen_item_table.py — 161 строка несёт объявление"
    "items.csv:spawn_w_milli:LIVE:.spawnWeight"
    "items.csv:spawn_count_max:DEAD:сколько штук кладётся в стопку при спавне — читателя нет, spec 17 числил его живым по ошибке"
    "items.csv:equip_slot:LIVE:.equipRole"
    "items.csv:durability:LIVE:item_durability"
    "items.csv:resist_kinetic:LIVE:.resist"
    "items.csv:resist_buckshot:LIVE:.resist"
    "items.csv:resist_energy:LIVE:.resist"
    "items.csv:resist_fire:LIVE:.resist"
    "items.csv:resist_psi:LIVE:.resist"
    "items.csv:resist_chemistry:LIVE:.resist"
    "items.csv:science_value:DEAD:исследований и крафта высоких тиров нет"
    "items.csv:contraband_score:DEAD:досмотра, режима и фракционных проверок нет — механика задумана автором и не в роадмапе"
    "items.csv:deceptive_score:DEAD:обмана, подделок и торга по подлинности нет"
    "items.csv:action:LIVE:item_action"
    "items.csv:use_a:LIVE:item_verbs"
    "items.csv:effects:LIVE:item_effects"
    # 2026-11-14 (решение владельца: «у каждого предмета своя длина»): длина
    # окна деяния предметом; читатель — дверь утоления (`serve_start`).
    "items.csv:use_ms:LIVE:kItemUseMs"
    "items.csv:par_pct:LIVE:.parPct"
    "items.csv:ammo_id:DEAD:gen_ranged_table читает ammo_item из weapons_ranged.csv и в этот столбец не ходит — обвинение spec 17 §2.2 снято 2026-09-30"
    "items.csv:craft_mechanics:LIVE:.comp"
    "items.csv:craft_electronics:LIVE:.comp"
    "items.csv:craft_consumables:LIVE:.comp"
    "items.csv:craft_bio:LIVE:.comp"
    "items.csv:craft_chemical:LIVE:.comp"
    "items.csv:craft_metal:LIVE:.comp"
    "items.csv:craft_psimatter:LIVE:.comp"
    "items.csv:craft_metamatter:LIVE:.comp"
    "items.csv:craft_station:LIVE:craft_station_ok"
    "items.csv:tag_count:DEAD:тегового крафта нет — spec 03 проектирует его, не зная, что данные уже размечены"
    "items.csv:tags_hot:DEAD:тегового крафта нет"
    # 2026-11-28: тег `document` — архивная рамка карточки инвентаря.
    "items.csv:tags_all:LIVE:kItemIsDocument"
    "items.csv:desc_ru:LIVE:item_desc"
    "items.csv:mass_g:LIVE:.massG"
    "items.csv:light:LIVE:.light"
    "items.csv:flight_light:LIVE:item_flight_light"
    "items.csv:prop:LIVE:.prop"
    "items.csv:carry:LIVE:item_carry"
    "items.csv:tier:LIVE:.tier"
    # --- data/lights.csv: 9 столбцов (CANON S32 П4а 2026-12-01) -----------
    "lights.csv:id:GEN:slug строки lights.csv — ключ LightId"
    "lights.csv:color_r_e3:LIVE:light_color"
    "lights.csv:color_g_e3:LIVE:light_color"
    "lights.csv:color_b_e3:LIVE:light_color"
    "lights.csv:radius_mm:LIVE:.radiusMm"
    "lights.csv:intensity_e3:LIVE:.intensityE3"
    "lights.csv:cone_deg:LIVE:.coneDeg"
    "lights.csv:flicker:LIVE:.flicker"
    "lights.csv:note:GEN:комментарий у строки таблицы lights.csv"
    # --- data/interactables.csv: 10 столбцов (CANON S32 П4б, S34 Б10, Б20, Б6/Р5) ----
    "interactables.csv:id:GEN:ключ строки смысла interactables.csv"
    "interactables.csv:kind:GEN:вид поведения из закрытого словаря InteractKind"
    "interactables.csv:prompt:LIVE:.prompt"
    "interactables.csv:verbs:LIVE:kInteractVerbs"
    "interactables.csv:actions:LIVE:kInteractActs"
    "interactables.csv:disassemble:LIVE:interact_disassembles"
    "interactables.csv:pose_node:WRITEONLY:.poseNode"
    "interactables.csv:requires:LIVE:container_lock"
    "interactables.csv:need_item:LIVE:.needItem"
    "interactables.csv:note:GEN:комментарий у строки таблицы interactables.csv"
    # --- data/props.csv: 11 столбцов модели (CANON S32 П4г 2026-12-01) ----
    "props.csv:id:GEN:slug строки props.csv — ключ PropId + kPropIds"
    "props.csv:name:GEN:показное имя пропа — генератор отказывает пустому, читателя в игре нет"
    "props.csv:shape:LIVE:d.shape"
    "props.csv:fall_mode:LIVE:.fallMode"
    "props.csv:mat:LIVE:.matId"
    "props.csv:mass_g:LIVE:.massG"
    "props.csv:size_x_m:LIVE:.sizeXMm"
    "props.csv:size_y_m:LIVE:.sizeYMm"
    "props.csv:size_z_m:LIVE:.sizeZMm"
    "props.csv:fill_mat:LIVE:.fillMatId"
    "props.csv:fill_kg:LIVE:prop_fill_atoms"
    "names.csv:id:GEN:ascii-имя строки — по нему строку называют таблицы и авторские записи"
    "names.csv:part:GEN:раскладывает номера строк по массивам kFirstNamesMale, kFirstNamesFemale и kSurnames"
    "names.csv:ru_m:LIVE:.ruM"
    "names.csv:ru_f:LIVE:.ruF"
    "names.csv:note:GEN:довод строки — комментарий у строки таблицы в заголовке"
    "factions.csv:id:GEN:ascii-имя строки — ключ пар faction_relations.csv и ссылок других таблиц"
    "factions.csv:ru:LIVE:faction_name"
    "factions.csv:color_r_e3:LIVE:faction_color"
    "factions.csv:color_g_e3:LIVE:faction_color"
    "factions.csv:color_b_e3:LIVE:faction_color"
    "factions.csv:society:LIVE:kSocietyCount"
    "factions.csv:mob_rel:LIVE:kMobVsFaction"
    "factions.csv:sell_mult_e3:LIVE:kFactionSellMultE3"
    "factions.csv:note:GEN:довод строки — в код не идёт"
    "faction_relations.csv:a:GEN:имя строки factions.csv — генератор отказывает неизвестному и повторной паре"
    "faction_relations.csv:b:GEN:имя строки factions.csv — генератор отказывает неизвестному и повторной паре"
    "faction_relations.csv:rel:LIVE:kBaseFactionRel"
    "brain_shares.csv:faction:LIVE:.shareFaction"
    "brain_shares.csv:floor:LIVE:.shareFloor"
    "brain_shares.csv:brain:LIVE:->shareBrain"
    "brain_shares.csv:share:LIVE:.shareWeight"
    "brain_shares.csv:note:GEN:довод строки — в код не идёт"
)

# Разбиение строк, переживающее `;` И `[ ]`. Перенесено из check_source_rules.cmake,
# где problems.md §46 записывает, почему скобки важны.
macro(_giga_read_lines _path _out)
    file(READ "${_path}" _giga_raw)
    string(REPLACE ";" "@GIGA_SEMI@" _giga_raw "${_giga_raw}")
    string(REPLACE "[" "@GIGA_LB@" _giga_raw "${_giga_raw}")
    string(REPLACE "]" "@GIGA_RB@" _giga_raw "${_giga_raw}")
    string(REPLACE "\r" "" _giga_raw "${_giga_raw}")
    string(REPLACE "\n" ";" _giga_raw "${_giga_raw}")
    set(${_out} "${_giga_raw}")
endmacro()

set(violations "")

# ---------------------------------------------------------------------------
# 1. ВАЛИДАТОР ФОРМЫ — судим ВХОД, а не выход regex'а
# ---------------------------------------------------------------------------
# Обломок, отколотый точкой с запятой, формы не имеет, и без этой проверки он
# молча уехал бы в храповик как «столбец, которого нет в CSV».
foreach(_row IN LISTS GIGA_CSV_COLUMNS)
    if(NOT _row MATCHES "^[a-z0-9_]+\\.csv:[a-z0-9_]+:(LIVE|WRITEONLY|DEAD|GEN):.")
        list(APPEND violations
            "МАЛФОРМ: [${_row}] — строка обязана читаться `csv:столбец:ВЕРДИКТ:символ-или-причина` и не содержать `;`, который CMake превращает в разделитель списка ВНУТРИ кавычек")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# 2. ПОКРЫТИЕ CSV — число, а не самоощущение
# ---------------------------------------------------------------------------
file(GLOB _csv_paths "${GIGA_ROOT}/data/*.csv")
set(_csv_names "")
foreach(_p IN LISTS _csv_paths)
    get_filename_component(_n "${_p}" NAME)
    list(APPEND _csv_names "${_n}")
endforeach()
list(LENGTH _csv_names _csv_total)
if(_csv_total LESS 15)
    list(APPEND violations
        "СЛЕПОТА: найдено CSV ${_csv_total} — глоб по data/*.csv ослеп")
endif()

foreach(_n IN LISTS _csv_names)
    list(FIND GIGA_CSV_COVERED "${_n}" _i1)
    list(FIND GIGA_CSV_UNCOVERED "${_n}" _i2)
    if(_i1 LESS 0 AND _i2 LESS 0)
        list(APPEND violations
            "НОВЫЙ CSV: data/${_n} не объявлен ни в GIGA_CSV_COVERED, ни в GIGA_CSV_UNCOVERED — покрытие обязано оставаться числом, поэтому файл надо разобрать ритуалом или объявить непокрытым")
    endif()
    if(_i1 GREATER_EQUAL 0 AND _i2 GREATER_EQUAL 0)
        list(APPEND violations "ДВАЖДЫ: data/${_n} стоит в обоих списках")
    endif()
endforeach()
foreach(_n IN LISTS GIGA_CSV_COVERED GIGA_CSV_UNCOVERED)
    list(FIND _csv_names "${_n}" _i)
    if(_i LESS 0)
        list(APPEND violations
            "ФАНТОМ CSV: ${_n} объявлен в списке покрытия, а файла data/${_n} нет — строка обязана умереть вместе со своим предметом, тем же коммитом")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# 3. ХРАПОВИК НАСЕЛЕНИЯ: столбец без строки и строка без столбца
# ---------------------------------------------------------------------------
# Читаем ШАПКУ каждой покрытой CSV — население гейта это её столбцы, а не имена
# функций. У имени столбца соглашения нет по построению, значит нет и слепого
# пятна, которое стоило `wired` 5.6% покрытия.
set(_all_declared "")
foreach(_csv IN LISTS GIGA_CSV_COVERED)
    set(_path "${GIGA_ROOT}/data/${_csv}")
    if(NOT EXISTS "${_path}")
        continue()   # уже названо фантомом выше
    endif()
    _giga_read_lines("${_path}" _lines)
    list(GET _lines 0 _header)
    string(REPLACE "," ";" _cols "${_header}")
    list(LENGTH _cols _ncols)
    if(_ncols LESS 2)
        list(APPEND violations "ШАПКА: data/${_csv} — в шапке ${_ncols} столбцов, чтение шапки сломалось")
    endif()
    foreach(_col IN LISTS _cols)
        string(STRIP "${_col}" _col)
        set(_found FALSE)
        foreach(_row IN LISTS GIGA_CSV_COLUMNS)
            if(_row MATCHES "^${_csv}:${_col}:")
                set(_found TRUE)
                break()
            endif()
        endforeach()
        if(NOT _found)
            list(APPEND violations
                "СТОЛБЕЦ БЕЗ ВЕРДИКТА: ${_csv}:${_col} — новый столбец обязан быть разобран ритуалом и объявлен LIVE/WRITEONLY/DEAD/GEN в tools/check_csv_columns.cmake")
        endif()
        list(APPEND _all_declared "${_csv}:${_col}")
    endforeach()
endforeach()

foreach(_row IN LISTS GIGA_CSV_COLUMNS)
    string(REGEX MATCH "^[a-z0-9_]+\\.csv:[a-z0-9_]+" _key "${_row}")
    if(_key STREQUAL "")
        continue()   # малформ, уже названо
    endif()
    list(FIND _all_declared "${_key}" _i)
    if(_i LESS 0)
        list(APPEND violations
            "ВЕРДИКТ БЕЗ СТОЛБЦА: ${_key} — такого столбца в шапке CSV больше нет. Столбец переименован или удалён — снять строку ТЕМ ЖЕ коммитом, чтобы объявление не переживало свой предмет")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# 4. ЧИТАТЕЛИ: измеряем то, что объявлено
# ---------------------------------------------------------------------------
# Файл СГЕНЕРИРОВАН, если его первая строка — маркер генератора. Список
# сгенерированных файлов руками НЕ пишется: он выводится из дерева, как и у
# check_tables_fresh, которому спека входов не нужна по построению.
file(GLOB_RECURSE _src_files "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.cpp")
set(_hand_files "")
set(_generated 0)
foreach(_f IN LISTS _src_files)
    _giga_read_lines("${_f}" _l)
    list(GET _l 0 _first)
    if(_first MATCHES "^// GENERATED by tools/gen_")
        math(EXPR _generated "${_generated} + 1")
    else()
        list(APPEND _hand_files "${_f}")
    endif()
endforeach()
list(LENGTH _hand_files _hand_count)
if(_generated LESS 10 OR _hand_count LESS 100)
    list(APPEND violations
        "СЛЕПОТА: рукописных файлов ${_hand_count}, сгенерированных ${_generated} — глоб по src/ или маркер генератора сломались")
endif()

# ЧИТАТЕЛЬ символа T — строка, которая:
#   * лежит в НЕсгенерированном файле под src/ (tests/ не считается жизнью — это
#     тот же закон, что у `wired`, и критерий §83.2 автоматом не выражается);
#   * не комментарий;
#   * начинается НЕ с нулевой колонки — определение и объявление функции в этом
#     дереве не имеют отступа, а вызов имеет всегда, потому что живёт в теле.
#     Тот же дискриминатор, что у check_wired.cmake, и работает он по той же
#     причине;
#   * не объявление поля: `тип имя;` в структуре и `extern ... имя;` — это
#     ОПИСАНИЕ столбца, а не его чтение. Именно смешение этих двух и делает
#     мёртвое поле похожим на живое при взгляде грепом.
function(_giga_count_readers _token _out_count _out_where)
    # Экранируем regex-значимые символы: у токенов-полей первый символ — точка
    # (`.massG`), и незаэкранированная точка в CMake regex значит «любой символ».
    string(REPLACE "." "\\." _tok_rx "${_token}")
    set(_count 0)
    set(_where "")
    foreach(_f IN LISTS _hand_files)
        file(READ "${_f}" _raw)
        string(FIND "${_raw}" "${_token}" _pos)
        if(_pos LESS 0)
            continue()   # дешёвый отсев: токена в файле нет вообще
        endif()
        _giga_read_lines("${_f}" _lines)
        set(_ln 0)
        foreach(_line IN LISTS _lines)
            math(EXPR _ln "${_ln} + 1")
            # Определение/объявление с нулевой колонки.
            if(_line MATCHES "^[A-Za-z_]")
                continue()
            endif()
            string(STRIP "${_line}" _s)
            if(_s MATCHES "^//" OR _s MATCHES "^\\*" OR _s MATCHES "^#")
                continue()
            endif()
            if(NOT _s MATCHES "${_tok_rx}([^A-Za-z0-9_]|$)")
                continue()
            endif()
            # Объявление поля: `тип имя;`, `тип имя[5];`, `extern ... имя;`.
            # Точка с запятой здесь пишется как `@GIGA_SEMI@`, потому что
            # _giga_read_lines обязан её обезвредить — иначе CMake разорвал бы
            # файл на элементы списка по каждому `;` в коде. Ловушка
            # [cmake-text-gate-traps] второй раз в одном гейте: первая редакция
            # этой строки искала литеральную `;`, не находила НИКОГДА, и гейт
            # объявил читателями семь объявлений полей в monster_traits.h.
            # Найдено прогоном, не чтением.
            if(NOT _token MATCHES "^\\.")
                if(_s MATCHES "^[A-Za-z_][A-Za-z0-9_:<>,*&@ \t]*[ \t*&]${_tok_rx}[ \t]*(@GIGA_LB@[0-9]*@GIGA_RB@)?[ \t]*@GIGA_SEMI@")
                    continue()
                endif()
            endif()
            math(EXPR _count "${_count} + 1")
            if(_where STREQUAL "")
                file(RELATIVE_PATH _rel "${GIGA_ROOT}" "${_f}")
                set(_where "${_rel}:${_ln}")
            endif()
        endforeach()
    endforeach()
    set(${_out_count} ${_count} PARENT_SCOPE)
    set(${_out_where} "${_where}" PARENT_SCOPE)
endfunction()

# Закавыченное имя столбца в генераторе. Кавычки обязательны: имя столбца
# встречается ещё и в прозе docstring'ов, а проза — не чтение. Ровно на этом
# ловится `ammo_id`, чей единственный след в gen_ranged_table.py — фраза
# «"ammo_id needs interned string ids"» внутри докстринга.
function(_giga_in_generators _col _out)
    file(GLOB _gens "${GIGA_ROOT}/tools/gen_*.py")
    set(_hit FALSE)
    foreach(_g IN LISTS _gens)
        file(READ "${_g}" _raw)
        string(FIND "${_raw}" "\"${_col}\"" _p1)
        string(FIND "${_raw}" "'${_col}'" _p2)
        if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0)
            set(_hit TRUE)
            break()
        endif()
    endforeach()
    set(${_out} ${_hit} PARENT_SCOPE)
endfunction()

set(_n_live 0)
set(_n_writeonly 0)
set(_n_dead 0)
set(_n_gen 0)
foreach(_row IN LISTS GIGA_CSV_COLUMNS)
    if(NOT _row MATCHES "^([a-z0-9_]+\\.csv):([a-z0-9_]+):(LIVE|WRITEONLY|DEAD|GEN):(.*)$")
        continue()   # малформ, уже названо
    endif()
    set(_csv "${CMAKE_MATCH_1}")
    set(_col "${CMAKE_MATCH_2}")
    set(_verdict "${CMAKE_MATCH_3}")
    set(_tail "${CMAKE_MATCH_4}")

    if(_verdict STREQUAL "LIVE")
        math(EXPR _n_live "${_n_live} + 1")
        _giga_count_readers("${_tail}" _cnt _where)
        if(_cnt EQUAL 0)
            list(APPEND violations
                "ЖИВОЙ БЕЗ ЧИТАТЕЛЯ: ${_csv}:${_col} объявлен LIVE через `${_tail}`, но ни одна строка в НЕсгенерированном файле под src/ его не читает. Читателя снесли — столбец стал write-only, и строку надо перевести в WRITEONLY тем же коммитом (либо назвать другой символ, если цепочка просто переехала)")
        endif()
    elseif(_verdict STREQUAL "WRITEONLY")
        math(EXPR _n_writeonly "${_n_writeonly} + 1")
        _giga_count_readers("${_tail}" _cnt _where)
        if(_cnt GREATER 0)
            list(APPEND violations
                "МЁРТВЫЙ ОЖИЛ: ${_csv}:${_col} объявлен WRITEONLY, а поле `${_tail}` читается в ${_where}. Это ХОРОШАЯ новость — перевести строку в LIVE и опустить пин writeonly= в CMakeLists.txt ТЕМ ЖЕ коммитом")
        endif()
    elseif(_verdict STREQUAL "DEAD")
        math(EXPR _n_dead "${_n_dead} + 1")
        _giga_in_generators("${_col}" _in_gen)
        if(_in_gen)
            list(APPEND violations
                "МЁРТВЫЙ ОЖИЛ: ${_csv}:${_col} объявлен DEAD, а генератор его читает (имя столбца стоит закавыченным в tools/gen_*.py). Столбец подключают — перевести строку в LIVE/WRITEONLY/GEN и опустить пин dead= в CMakeLists.txt ТЕМ ЖЕ коммитом")
        endif()
        _giga_count_readers("${_col}" _cnt _where)
        if(_cnt GREATER 0)
            list(APPEND violations
                "МЁРТВЫЙ ОЖИЛ: ${_csv}:${_col} объявлен DEAD, а его имя читается в ${_where}. Перевести строку и опустить пин dead= тем же коммитом")
        endif()
    else() # GEN
        math(EXPR _n_gen "${_n_gen} + 1")
        _giga_in_generators("${_col}" _in_gen)
        if(NOT _in_gen)
            list(APPEND violations
                "ГЕНЕРАТОРНЫЙ БЕЗ ГЕНЕРАТОРА: ${_csv}:${_col} объявлен GEN, но закавыченного имени столбца нет ни в одном tools/gen_*.py. Сверку или ключ убрали — столбец стал мёртвым, перевести строку в DEAD и поднять пин dead= тем же коммитом")
        endif()
    endif()
endforeach()

# ---------------------------------------------------------------------------
# 5. ВЕРДИКТ
# ---------------------------------------------------------------------------
list(LENGTH violations _nv)
list(LENGTH GIGA_CSV_COVERED _n_covered)
if(_nv GREATER 0)
    foreach(_v IN LISTS violations)
        message(WARNING "${_v}")
    endforeach()
    message(FATAL_ERROR "GIGA_CSV_COLUMNS=FAIL (${_nv} problems)")
endif()

math(EXPR _n_total "${_n_live} + ${_n_writeonly} + ${_n_dead} + ${_n_gen}")
message(STATUS
    "GIGA_CSV_COLUMNS=PASS covered=${_n_covered}/${_csv_total} columns=${_n_total} "
    "live=${_n_live} gen=${_n_gen} writeonly=${_n_writeonly} dead=${_n_dead}")
