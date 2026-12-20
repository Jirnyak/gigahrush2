# Отчёт NEON-85: каноническая интеграция реактивной речи V5 (Дорожка Р, шаги Р1–Р4)

Работа выполнена по плану `Docs/design_audits/MARKO_LINE_GLOBAL_PLAN_2026_12_20.md` (раздел 3.2). Все 300 живых реактивных реплик переведены в канонический путь речи ядра (`data/speech_lines.csv`, `assets/lore/speech_lines_en.csv`, `assets/lore/speech_causal_meta.csv`), мёртвый второй путь (`assets/lore/reactive_gameplay_barks_v5_ru.csv` и `Docs/scripts/gen_reactive_barks_v5.py`) удалён.

## 1. Аудит пути речи ядра (Р1)

Срез снят по графу вызовов `codebase-memory` (`trace_path` на `speech_say` и `speech_bucket`) и коду `src/game/speech.h`, `src/game/speech.cpp`, `src/app/main.cpp`, `src/game/conversation.cpp`, `tools/gen_speech_table.py`.

| Звено цепочки | Файл и строки | Точный контракт и лимиты |
|---|---|---|
| Таблица RU | `data/speech_lines.csv:1` | Шапка `situation,faction,text_ru` заперта в `tools/core_lock.txt:19`. Число строк выросло с 6357 до 6657. |
| Парная таблица EN | `assets/lore/speech_lines_en.csv:1` | Файла `data/speech_lines_en.csv` в дереве нет; каноническая пара EN живёт в `assets/lore/speech_lines_en.csv` (`row_idx,situation,faction,text_en`), проверяется `Docs/scripts/lint_english_slop.py --strict` в паритете 1:1 с RU. |
| Причинная разметка | `assets/lore/speech_causal_meta.csv:1` | 15 столбцов (`row_idx`, `text_hash`, `situation`, `faction`, `when`, `on_verb`, `after_verb`, `prio`, `flags`, `emotion`, `actor_archetype`, `intensity`, `reply_tag`, `vpk_has_ru_v2`, `vpk_clip_key`). Генератор сверяет точное число строк и `fnv1a64` текста `text_ru`. |
| Генератор | `tools/gen_speech_table.py:45,56,81` | Пишет `src/game/speech_table.cpp` и `src/game/speech_count.h`. Жёсткие пороги: `MAX_LINE_BYTES = 140` байт UTF-8, ноль цифр, ноль `"` в тексте, ноль дублей, проверка `TONE_BLACKLIST`, `INTERNAL_BLACKLIST`, `data/conditions.csv` и `data/verbs.csv`. |
| Хранение и индекс | `src/game/speech.h:23-84` | 13 ситуаций `SpeechSituation`, 5 обществ из `data/factions.csv` (`society == 1`) + слот `ANY`. Индексы `SpeechBucket::first/count` и `lineIdx` имеют тип `uint16_t` (потолок 65534 строк, `kSpeechNoLine = 0xFFFFu`), `SpeechMeta` 8 байт. |
| Живой выбор | `src/game/speech.cpp:166-220,396-424` | `speech_pick_conditional` проверяет `m.onVerb == triggerVerb`, `speech_gate_before_speak` и `cond_eval(cond, m.when)`, выбирая наивысший `prio` (0..3). Вызов из цикла `src/app/main.cpp:1693-1698` передаёт `speechCond` (`self = talkerEnt`, `partner = player`) и `triggerVerb = kVerbNone`. |
| Вход в диалоге | `src/game/conversation.cpp:157-181` | Слот `{bark}` вызывает `speech_compose`, а при пустом результате откатывается на `speech_say(..., Ambient, faction, seed)`. |

### Что работает в игре прямо сейчас, а что ждёт фразовой двери

Строки с заполненным `when` и пустым `on_verb` срабатывают в живой игре уже сейчас на каждом тике речи (`src/app/main.cpp:1693-1698`, пауза 3 с, радиус 6 м). Строки с `on_verb` (`rob`, `kill`, `anomaly`, `combat`, `flee`, `heal`, `eat`, `drink`) ждут передачи непустого `triggerVerb` при публикации факта в фразовой двери системы 24.

## 2. Интеграция 300 переписанных строк (Р2) и снос V5 (Р3)

Исходный корпус `assets/lore/reactive_gameplay_barks_v5_ru.csv` набирал `SLOP_SCORE = 36.7` в `lint_russian_slop.py --strict` из-за 62 рубленых двухчастных хайку (20.7% при потолке 6%), 40 афористичных концовок и попадания в чёрный список генератора (`избранный` в строке 196). Вместо копипаста корпус переписан с нуля на 20 живых игровых поводов, каждый из которых опирается на реальную ситуацию `SpeechSituation`, условие `data/conditions.csv` и глагол `data/verbs.csv`:

1. Социальные и репутационные реакции: `partner_friendly` (`data/conditions.csv:86`), `partner_hostile` (`data/conditions.csv:88`), `partner_trusted` (`data/conditions.csv:87`) в `SOCIAL`.
2. Средовые угрозы: `in_water` (`data/conditions.csv:21`), `in_acid` (`data/conditions.csv:44`), `in_acid_unprotected` (`data/conditions.csv:45`), `in_fire` (`data/conditions.csv:46`), `in_methane` (`data/conditions.csv:47`), `in_toxic_gas_unmasked` (`data/conditions.csv:27`), `in_smoke_unmasked` (`data/conditions.csv:29`).
3. Самосбор и гермозона: `samosbor_active` (`data/conditions.csv:31`), `siren_howling` (`data/conditions.csv:119`), `in_hermetic_samosbor` (`data/conditions.csv:83`, только шёпот `Whisper` в `HIDE`).
4. Нужды, ранение и страх: `HUNGER` (`eat`), `THIRST` + `no_water_bottle` (`data/conditions.csv:147`, `drink`), `WOUNDED` + `has_ai2_medkit` (`data/conditions.csv:71`, `heal`), `FEAR` (`flee`).
5. Бой, кража и логова: `deed_killer` (`data/conditions.csv:90`, `kill`), `armed_firearm_rifle`/`shotgun`/`pistol` (`data/conditions.csv:139-141`, `combat`), `in_storage` (`data/conditions.csv:50`, `store`) + `on_verb=rob` (`data/verbs.csv:20`), `in_nest_room` (`data/conditions.csv:84`) и `deed_brawler` (`data/conditions.csv:92`).

Итоги проверки и сноса:

- Добавлено 300 строк RU (`data/speech_lines.csv`), 300 строк EN (`assets/lore/speech_lines_en.csv`), 300 записей метаданных (`assets/lore/speech_causal_meta.csv`, `vpk_has_ru_v2 = 0` до озвучки).
- Распределение ровное: по 60 строк на каждую из 5 фракций ядра (`CITIZENS`, `LIQUIDATORS`, `CULTISTS`, `SCIENTISTS`, `WILD`), 0 дублей по всему массиву 6657 строк, максимум длины 126 байт UTF-8 в RU и 80 байт в EN (потолок 140).
- Изолированный замер 300 новых строк: RU `SLOP_SCORE = 0.0`, `HARD_ERRORS = 0/0/0` (`em_dash = 0.7%`, `haiku = 0.0%`, `? = 13.0%`, `... = 12.7%`); EN `SLOP_SCORE = 0.0`, `HARD_ERRORS = 0`.
- Двойной прогон `tools/gen_speech_table.py` дал побайтное совпадение SHA-256 на `src/game/speech_table.cpp` (`3ea8ff3a4afaf280287570f4abc95ebdf9f420d21b1130787d1d4c23a8406cb3`) и `src/game/speech_count.h` (`3bb6d9c45c07b1770c5962c1ce0afaa172990907cbe0da04f3b6f833391ce725`).
- Файлы `assets/lore/reactive_gameplay_barks_v5_ru.csv` и `Docs/scripts/gen_reactive_barks_v5.py` удалены.

## 3. Вопросы владельцу: чего не хватает в словах ядра для оставшихся поводов V5 (Р4)

Поводы ниже намеренно не внесены в `data/speech_lines.csv` под фиктивными условиями, чтобы житель не выкрикивал ложную реакцию без события в мире. Проверена база `data/conditions.csv` (204 строки), `data/verbs.csv` (26 строк), `src/game/condition_body.cpp` и `src/game/condition.cpp`.

| Повод V5 | Чего нет в текущих таблицах и коде | Адреса в коде и таблицах | Вопрос владельцу |
|---|---|---|---|
| `LIGHT_LOST` | В `src/game/condition_body.cpp:162-173` атом `CondAtomKind::Light` уже стоит, но в `data/conditions.csv:1-205` нет ни одной строки с `light:`. При этом атом меряет статическую темноту, а не событие погасшей лампы. | `src/game/condition_body.cpp:162-173`, `data/conditions.csv:1-205` | Добавляем строку `!light:self::10` в `data/conditions.csv` для реплик про темноту, или ждём событие-факт погасшей лампы в системе 24? |
| `CORPSE_LOOT_WITNESS` | В `data/conditions.csv:91` есть `deed_robber` (`deed:self:rob:1`), но он проверяет деяние самого говорящего (`self`), а не собеседника (`partner`). Глагол `rob` есть (`data/verbs.csv:20`). | `data/conditions.csv:91`, `src/game/condition.cpp:51-60`, `data/verbs.csv:20` | Нужна ли строка `partner_robber` (`deed:partner:rob:1`) в `data/conditions.csv`, или свидетель кражи получает реплику только через `on_verb=rob`? |
| `PLAYER_STARE` | Нет атома угла взгляда собеседника и времени удержания прицела на говорящем. | `src/game/condition_body.cpp:73-181`, `data/conditions.csv:86-88` | Нужен ли такой повод ядру, или реакции на сближение держатся только на отношении (`partner_hostile`) и оружии в руках? |
| `FOLLOWED` | Нет атома «собеседник идёт следом дольше N секунд». | `src/game/condition_body.cpp:73-181`, `data/verbs.csv:12,23` | То же: нужен ли факт преследования в восприятии (система 33), или повод снимаем? |
| `BODY_BUMP` | Физический толчок капсул не публикует глагол или факт в `data/verbs.csv` и не отражён в `data/conditions.csv`. | `data/verbs.csv:18` (`strike` только удар), `src/game/condition_body.cpp:73-181` | Делаем ли отдельный факт толчка, или толчок в мире не требует речи? |
| `HOME_INTRUDE` | Атом `Room`/`Offers` (`src/game/condition_body.cpp:125-135`) знает тип комнаты (`hermetic`, `nest`, `work`, `store`), но не знает владельца комнаты и статус «чужой вошёл». | `src/game/condition_body.cpp:125-135`, `data/conditions.csv:30,42,48-50,84` | Добавится ли проверка владельца комнаты в `Room`, или охрана комнаты идёт через `in_storage`/`in_work_room` + `partner_hostile`? |
| `CONTAINER_TOUCH` | Есть деяние `rob` (`data/verbs.csv:20`), но нет события открытия чужого контейнера до кражи. | `data/verbs.csv:20`, `data/conditions.csv:50` | Нужна ли реакция на открытие ящика до взятия вещи, или хватает реакции на факт `rob`? |
| `CONV_WALKAWAY` | Обрыв разговора не публикует глагол в `data/verbs.csv` и не передаёт `triggerVerb` в `speech_say`. | `src/game/conversation.cpp:157-181`, `data/verbs.csv:10` | Нужна ли реплика вдогонку при уходе из диалога, или тихий выход из разговора предпочтительнее? |
| `GIFT_RECEIVED` | Есть глагол `trade` (`data/verbs.csv:8`), нет глагола безвозмездной передачи и условия факта дара. | `data/verbs.csv:8,22` (`trade`, `fulfil`), `data/conditions.csv:1-205` | Пойдёт ли благодарность за дар через `on_verb=trade`/`fulfil` в системе 24? |
| `DOOR_LOCKED` | Упор в запертую дверь не выражен ни условием в `data/conditions.csv`, ни глаголом в `data/verbs.csv`. | `data/conditions.csv:2` (`own_item`), `data/verbs.csv:1-27` | Нужен ли повод «дверь заперта» для речи жителей на маршруте? |
| `COLLAPSE_NEAR` | Разрушение материи рядом с телом не имеет условия в `data/conditions.csv` и глагола в `data/verbs.csv`. | `data/verbs.csv:1-27`, `data/conditions.csv:1-205` | Публикует ли разрушение факт в восприятие системы 33 для крика обвала? |
| `NEED_ASK` (`partner_has_food`) | Атом `Bag` (`src/game/condition_body.cpp:74-88`) проверяет только конкретный предмет по `id`, тега «любая еда» нет. | `src/game/condition_body.cpp:74-88`, `data/conditions.csv:146-147` | Нужен ли тег предмета в `Bag`, или для просьб о еде и воде хватает ситуаций `HUNGER` и `THIRST`? |
| `LIMP_INJURY` / `SURRENDER` | В `data/conditions.csv` нет атомов критического здоровья (`hp < 25%`), ранения ноги и пустого магазина; сейчас реплики живут в общих ситуациях `WOUNDED` и `FEAR`. | `src/game/speech.h:29-30,47`, `src/game/condition_body.cpp:73-181` | Нужны ли атомы порога здоровья и травмы ноги в `conditions.csv`, как указано в `markoaudit/plans/speech-question-2026-12-18.md:48`? |
