# Agent Instructions — gigahrush2

> **MANDATORY SESSION INTAKE & ROUTING:**
> Every agent (and spawned subagent) working on GigaHrush 2 MUST read the following canonical documents before initiating non-trivial architectural, gameplay, or code modifications:
> 0. [BASIS.md](BASIS.md) — **ЧЕРТЁЖ ЯДРА: читается первым после кода** (владелец 2026-12-17:
>    «это первое, что все видят после самого кода и структуры ядра … архитектура, блюпринт,
>    самый широкий, покрывающий всё»). 34 системы базиса, их форма и границы; где чертёж
>    расходится с другим документом — прав чертёж, где с кодом — это долг кода.
>    Рядом с ним [GAME.md](GAME.md) — игра к выпуску: постулаты мира, тон и путь игрока
>    (владелец 2026-12-17: «пафос … как Вархаммер, то есть без сатиры и кривляний … внутри
>    себя он серьёзен в своём гигабезумии»). Его читает каждый, кто пишет строку с колонкой
>    `ru`: текст игрока пишется изнутри мира всерьёз.
> 1. [AGENTS.md](AGENTS.md) (Operational mandates, DOD/ECS rules, no-exceptions invariant)
> 2. [README.md](README.md) (Graf Irnyak / Klaus Schwab Architectural Manifesto & World Invariants)
> 3. [jirnyak.md](jirnyak.md) (Purge Mandate & Data-Driven Content Boundaries)
> 4. `master_prompt.md` — **удалён 2026-08-23** и заменён [CANON.md](CANON.md) + [NEXT_SESSION.md](NEXT_SESSION.md) + [problems.md](problems.md) (политика безлимитных токенов и директивы владельца перенесены ниже в этот файл)
> 5. **Карта кода — вывод прибора, не проза:** `python3 tools/code_map.py` — граф
>    включений `src/` по ступеням Лестницы (`tools/ladder_rungs.txt`): объявленная
>    ступень рядом с выводимой глубиной, члены циклов, включения вверх, двери из CANON
>    и живых планов с пометкой мёртвых; `… <модуль|каталог|файл>` — конус ниже/выше,
>    `… --doors` — все двери, `… --core` — доска ядра: что модуль этажа зовёт мимо окна,
>    писатели столбцов, двери только ради тестов, вызовы вверх на линкере. Нигде не хранится, поэтому не гниёт (метод timaert
>    `66890c2d`, слово владельца 2026-12-04). Карты кода прозой нет: SKELETON.md
>    (и до него `ARCHITECTURE.md`) — в `history/`, вместе с судьёй адресов `doc_refs`
>    и `docs_sync`, которые стерегли только его. «Как есть» отвечает код и приборы,
>    выведенные из него; новый факт о коде держит стена или храповик; долги без
>    своего ряда — [markoaudit/plans/code-revision.md](markoaudit/plans/code-revision.md)
>    (вход ревизии кода после замыкания ядра). Шаг сделан, когда тело коммита несёт
>    доказательство (замер, ctest, мутация) и статус плана правлен тем же коммитом.
> 6. [CANON.md](CANON.md) (Канон систем S1–S33 — эталон, относительно которого судятся
>    расхождения; записан со слов владельца 2026-08-17/19; S12 комнаты, S13 решение
>    агента, S14 контейнер, S15 время — 2026-08-20; S32 вещь и навес — 2026-11-30;
>    S33 ЛЕСТНИЦА — закон зависимости всего ядра, 2026-12-01; S34 БАЗИС ЯДРА — замыкание
>    форм, аттрактор всех работ, 2026-12-02 — архив `history/core-closure.md`; S35 КАРТА ЯДРА И
>    ЗАМОК — три рода слов, четыре вида модулей, мозг у каждого тела, 2026-12-06. Любой код сверяется с ним;
>    решения по эпикам — в markoaudit/plans/)
> 7. [CONTINUE.md](CONTINUE.md) (Промт-эстафета большой чистки: метод, состояние,
>    очередь, посадочные приёмы — вход для продолжающих сессий) и [NEXT_SESSION.md](NEXT_SESSION.md) (текущий вход следующей сессии)

> **СТАДИЯ ПОЛИРОВКИ ЯДРА И ЧИСТОК (владелец, 2026-12-17) — читать до первого коммита.**
> Владелец: «сейчас переходит проект в стадию ПОЛИРОВКИ ЯДРА И ЧИСТОК и доведения». Работа —
> привести код к чертежу [BASIS.md](BASIS.md); очередь срезов —
> [markoaudit/plans/basis-cut-2026-12-17.md](markoaudit/plans/basis-cut-2026-12-17.md). Три
> слова владельца того же дня, которыми судится любой коммит: (1) «тесты мы не любим и
> максимально их сносим» — дверь ядра ради теста, консоли или оболочки сносится вместе с
> проверкой; (2) про интерфейс — «нещадно снести … интерфейс ЗАСРАН»: экран показывает только
> то, что знает тело, оболочка мир не пишет («недопустимо и снести»); (3) «делай всё, что
> решил, что сносить … и ты из своих знаний и наших решений все эти формы и системы можешь
> улучшать, где видишь однозначно можно». Числа доски ядра (`python3 tools/code_map.py
> --numbers`) идут только вниз; подъём потолка «под замер» при слиянии владелец не разрешал.

> **СНОС И ЧИСТКА — ТАКОЙ ЖЕ ПРОГРЕСС К ВЫПУСКУ, КАК ДОБАВЛЕНИЕ (владелец, 2026-12-19) —
> читают все агенты обеих сторон, рой marko тоже, до первого коммита.** Владелец: «на данном
> этапе снос кода и чистка — это точно такой же прогресс (даже иногда больше) к релизу, как и
> добавление»; «мы много сносим, а игра не меняется, не становится хуже — значит, она
> становится чище и лучше, что очень важно». Обоснование — его же, математическое: «только
> добавляя, не сделать всего, а как раз добавляя и вычитая, ты сможешь создать что угодно»
> (в словах базиса ядра: одними плюсами из образующих достижима лишь часть форм, любая
> форма — их сумма с коэффициентами обоих знаков). И о ловушке: «психологически многие люди
> в ловушке — "о нет, как это: удалил много кода, мы топчемся на месте, мы не продвигаемся";
> но нет, это, строго говоря, иллюзия и заблуждение». Что из этого следует для каждого
> коммита и отчёта:
> 1. Срез-снос — самостоятельный результат. Он не ждёт «полезной» правки в том же коммите и не
>    оправдывается ею; сессия или волна, в которой только сносы, — полноценная работа.
> 2. Мера сноса — числа вниз при той же игре: строки, двери и писатели доски
>    (`python3 tools/code_map.py --numbers`), слова `tools/module_words.txt`, проверки и сюиты.
>    Работу не мерят числом добавленных строк, систем и фич.
> 3. «Игра не изменилась» — довод, и его несёт тело коммита: журнал симуляции или замер на той
>    же сцене до и после. Если снесённое что-то меняло в игре, это названо числом в том же теле.
> 4. Довод против сноса — игра от него становится хуже, и это названо числом. «Вдруг
>    пригодится» доводом не является: нужный код вернётся из истории git по чертежу. Речь о
>    коде ядра и оболочки; строки таблиц и модули контента судит закон «Контент вперёд
>    использования» ниже — их за отсутствие читателя не сносят.

> **ЯДРО — ИГРА БЕЗ ОБОЛОЧКИ, И СОБИРАЕТСЯ ОНО ОТДЕЛЬНО (владелец, 2026-12-18) — читать до первого
> коммита.** Владелец: «у нас должно быть минимальное ядро, и цель замыкания ядра — чтобы оно
> было изолировано, агностично к графической оболочке; поверх — модели, текстуры и контент …
> надо уже переводить на это, иначе игра собирается вечность, фризит комп, и разработка
> увязает»; «оно как игра должно работать: этаж симулируется, все системы работают, просто нет
> рендера»; «будем знать, где системы, а где контент … надо задать это как парадигму».
>
> 1. **Сборка ядра — своё дерево.** `GIGA_CORE_ONLY=ON` собирает `giga_core`, `giga_game`, их
>    тесты и гейты; Vulkan, SDL, ImGui, KTX, шейдеры и приложение в него не входят:
>    ```bash
>    cmake -S . -B build-core -DGIGA_CORE_ONLY=ON -DCMAKE_BUILD_TYPE=Release
>    cmake --build build-core -j8
>    ctest --test-dir build-core -j4 --output-on-failure --no-tests=error
>    ```
>    Замер 2026-12-18 (M2 Pro, Release): сборка с нуля 58 с, 172 единицы; `ctest` 9 гейтов — 81 с.
>    Файл ядра, которому для сборки нужна оболочка, в этом дереве не собирается — это стена.
> 2. **Шаг среза ядра проверяется в дереве ядра.** Коммит, который трогает только `src/core`,
>    `src/world`, `src/sim`, `src/ecs`, `src/game`, `tests/`, `tools/` и `data/*.csv`, гонит
>    сборку и `ctest` дерева ядра. Перед пушем — полная сборка и полный `ctest` один раз на всю
>    пачку: оболочка зовёт ядро дверями, и сломанную дверь видит только полная сборка. Коммит,
>    который трогает оболочку, шейдеры или ассеты, гонит полную сборку.
> 3. **Ядро обязано играть без оболочки.** Поднять этаж и тикать все системы должна одна дверь
>    ядра. Сегодня порядок тика — таблица `kFloorSteps` в `src/game/core.cpp` (51 строка), но
>    зовёт её только оболочка: `src/app/main.cpp` проходит таблицу 32 отрезками дверью
>    `core_tick_rows` и между отрезками сам ведёт ввод, руки, бросок и смерть игрока, речь и
>    замеры; мимо таблицы оболочка зовёт ещё пять шагов систем (`player_throw_step` в
>    `main.cpp`, четыре — в других файлах `src/app/`). Без оболочки игра не запускается. Срез —
>    раздел Т очереди [basis-cut](markoaudit/plans/basis-cut-2026-12-17.md); новый шаг системы в
>    `src/app/` не добавлять.
> 4. **Работа — по коду, системам и архитектуре.** Вид проверяет владелец на стенде; сессия по
>    ядру кадры не снимает и не разглядывает.

> **НЕ УВЕРЕН — СПРОСИ ЖИРНЯКА КОНКРЕТНЫМ ВОПРОСОМ (владелец, 2026-12-17) — читать до первого
> коммита.** Владелец: «если не уверены, есть противоречия и дыры, возможно, что-то
> потерялось — обращайтесь к Жирняку лично с КОНКРЕТНЫМ вопросом: у него в голове весь замысел,
> и архитектура, и все системы, как они должны работать; он ответит». Чертежи
> ([BASIS.md](BASIS.md), [GAME.md](GAME.md)) — запись замысла, а не сам замысел: дыру или
> противоречие в них не закрывают догадкой и не обходят кодом. Вопрос конкретный — что с чем
> расходится, с адресом строки. Чертёж правят по смыслу, одним законом за раз; владелец о
> пересказе чертежа другими словами: «главное, чтобы смысл не был потерян и не искажён».
> Прибор стиля смысла не видит. Слова чертежа — термины ([BASIS.md](BASIS.md), раздел 1).

> **ПЕРВЫЕ ЧЛЕНЫ РЯДА (владелец, 2026-12-18) — читать до первого коммита.** Владелец: «у нас ядро —
> линейный базис: нас волнует только первая, максимум вторая производная; остальные члены ряда мы
> избегаем»; «у нас огромные проблемы в первых членах ряда — мы до сих пор замыкаем ядро». Пока ядро
> не замкнуто, в `main` идёт только то, что меняет игру в первом порядке: образующая по чертежу,
> слияние двух систем в одну, снос, перевод литерала в строку, исправление видимого дефекта,
> ускорение с замером. Поправки высших порядков — регуляторы, компенсации, сглаживания, подстройка
> констант, «улучшение» вида или поведения поверх системы, которая ещё не стоит по чертежу, — не
> принимаются: они прячут дефект нижней системы и множат код, за которым некому следить.
>
> Проверка до коммита — все четыре пункта, ответ на каждый в теле коммита:
> 1. **Что изменилось числом.** Замер до и после на одной сцене или одном входе; разница больше шума
>    замера (для времени кадра — три прогона вперемежку, [performance.md](performance.md)).
>    Изменение в пределах шума — не изменение.
> 2. **Над чем правка властна.** Доля системы, которую правка способна изменить, названа числом.
>    Регулятор, управляющий тремя миллисекундами кадра из пятидесяти, своей цели не достигнет.
> 3. **Какой закон чертежа она исполняет.** Номер системы [BASIS.md](BASIS.md) и что в ней стало
>    ближе к закону. «Красивее», «плавнее», «компенсировать» — не закон.
> 4. **Одна ли это дорога.** Правка не кладёт второй путь рядом с первым и не закрывает дефект нижней
>    системы надстройкой над ней: тёмную сцену лечит лампа, а не кривая яркости; медленный проход —
>    сам проход, а не регулятор над ним.
>
> Код, который заявляет действие, а на замере его не даёт, сносится без обсуждения. Прецеденты.
> Принято: ускорение записи материи `8121e1dbe` — генерация этажей в 2,7 раза быстрее, разрушение
> в 6,5 раза, материя бит-в-бит на 20 этажах (проба — в теле `452c6109e`). Снято: регулятор теневого
> бюджета (`9407ef1e3`) — властен над 3 мс кадра из 47–100, гасил лампы в зависимости от скорости
> машины, в `--shot` был выключен.

> **ЭТАП ВЫПУСКА (владелец, 2026-11-29; уточнение 2026-12-02) — читать до первого коммита.** Jirnyak и
> marko1olo — партнёры 50/50. Игра у нас уже есть, ядро почти готово, страница в
> Стиме открыта: работа — довести и выпустить, а потом долго развивать. Окно на рынке
> открыто не вечно (такого сочетания техники сегодня нет ни у кого, но «3D-Noita»
> копают): выпускаемся быстрее, без переписываний на другой язык и теоретических решений.
> Запрет на рефакторинг снят владельцем 2026-12-02: чистота архитектуры, срезы Лестницы
> и распил монолитов вроде `main.cpp` по реальным швам (инкрементально, с зелёным `ctest`)
> разрешены; правки в зоне партнёра согласовываются с её хозяином. Довод — только прогон
> игры и число; тест, написанный агентом, доводом не считается. Роли, правила и факты
> (замер TypeScript против C++, рынок) — [problems.md](problems.md) §90.

> **ВСЁ ПО КОНТЕНТУ — ДОБАВЛЯТЬ, А НЕ СОВЕТОВАТЬ (владелец, 2026-12-04) — читать до первого
> коммита.** Любой совет по контенту сначала проверь: выражается ли он системами ядра? Если да —
> не пиши его в план, а добавь: (1) строкой таблицы `data/*.csv` (ссылки между таблицами —
> только по имени строки) или (2) модулем на C++ (пока), который берёт мир и пишет в него только
> словами ядра — закрытый список `tools/module_words.txt`, стена `source_rules` правило (е2).
> Модуль не берёт и не приносит в игру ничего, кроме словаря ядра; после замыкания ядра это
> закрепим компилятором, возможно мод-языком. Не выражается словарём — это не совет, а вопрос
> владельцу: какого слова не хватает ядру. Тексты игрока (диалоги, желания, записки, речь) —
> строки таблиц с ключом и столбцом `ru`, не литерал в C++ (CANON S27.4, английский —
> столбцом потом). **Не аркадка:** «3D-Noita» — фича, помогающая продаться, а не центр
> замысла; игра — системный честный симулятор мира ГигаХруща (твари, жильцы, самосбор, алайф,
> история, изотропия этажа, игрок не особенный — лучшее из ГХ1); бочки, кислота, огонь, обрушения —
> контент на языке движка. Сроки: трейлер — декабрь 2026, релиз Steam Early Access — конец зимы/весна
> 2027 под Steam-фест; релиз не жмёт — качество и чистое ядро.
>
> **Контент вперёд использования — можно (владелец, 2026-12-10).** Строку таблицы, ассет или модуль
> добавляй, даже если игра их пока не зовёт, лишь бы они были выражены системами ядра: существующими
> столбцами, словами `module_words.txt`, ссылками по имени. Больше контента — лучше; «нет читателя» —
> не довод сносить строку или модуль. Если неиспользованное чего-то стоит игре (память, загрузка), это
> долг системы, а не повод сносить контент. Правило не касается кода ядра: C++-имя строки (`cpp_name`),
> функция или дверь без вызова в игре — долг ядра, его судят как код.

> **ПОВТОР В МОДУЛЯХ — БЛАГО, ДВОЙНЫЕ СИСТЕМЫ В ЯДРЕ — СЛИВАТЬ (владелец, 2026-12-14) — читать до
> первого коммита.** Владелец: «если код дублируется в модулях и на языке систем — это благо; если есть
> дублирующиеся системы, которые делают похожее, — то надо сливать и сносить, приводить к системности:
> теоремный подход, базис ядра агностичных ортогональных систем и минимальные генераторы, порождающие
> язык». Две половины одного закона:
> 1. **Модули.** Повтор кода между модулями, написанный словами ядра, — «пруф модульности и
>    агностичности»; «правка одного модуля — это и есть правка одного модуля». Модуль — чёрный ящик
>    (CANON S35). Запрещено называть такой повтор долгом, «ценой правки ×N», двойником или браком,
>    приводить процент совпадения строк как находку, предлагать общую библиотеку, общую папку этажей
>    или дверь ядра ради снятия копий. Стена в коде стоит: `source_rules` (а)–(е) краснеет на попытку
>    вынести общее (корень `src/game/floors/`, включение чужого модуля), а не на копию. У модуля судят
>    вход и выход: слова ядра (`tools/module_words.txt`), запись материи, чтение реестра.
> 2. **Ядро.** Две системы, делающие похожее, — брак: слить в одну и снести вторую (CANON S34, закон
>    базиса: образующих минимум, они ортогональны и агностичны, всё остальное — их порождение).
>    Мерило — системы и слова ядра, а не строки кода.
>
> **Прецедент: вода через `put_atom` (владелец 2026-12-14: «мы теперь лучше контролируем ядро … это
> замыкание ядра и системность, она бесценна; пожалуйста, я умоляю вас, усвойте это и поймите»).** Четыре
> модуля (Archive, Collector, Depot, Hydroponics) лили воду прямой записью страниц; теперь — словом ядра
> `put_atom`, материя бит-в-бит та же, генерация 12–16 → 31–114 мс на этаж. Смысл — не починка обхода, а
> контроль: всё, что модуль делает с миром, идёт словами ядра, поэтому ядро знает о себе всё — какое слово
> замедляет генерацию этажа (здесь `put_atom`: ускорить его — ускорить все этажи разом), какие слова язык
> использует, кто и сколько. Язык ядра развивается как система: замер, ускорение и рост — над словами, а
> не над модулями. Цена перевода на слово ядра — не довод против: это число, которое теперь видно ядру.

> **ДОГОВОР ЯДРА И РОЯ (владелец, 2026-12-06; CANON S35; поправка того же дня на запрос
> владельца «ослабить для роя с минимальным риском» — оболочка и пин) — читают все агенты обеих
> сторон до первого коммита.** Ядро — структура, рой — объём: внутри строк и модулей полная
> свобода; файлы ядра правятся по чертежу (п. 6). Карта — [BASIS.md](BASIS.md): что закон, что
> строка, что модуль; долг кода перед чертежом — его раздел 8 и очередь
> [markoaudit/plans/basis-cut-2026-12-17.md](markoaudit/plans/basis-cut-2026-12-17.md).
> 1. **Класс файла** — `tools/core_boundary.txt`, гейт ctest `core_lock`: `open` — рою свободно
>    (строки `data/*.csv`, тела модулей `src/game/floors/`, `src/game/programs/`, ассеты);
>    `shell` — рою открыт, кроме `src/app/main.cpp` (монолит, в нём работают линии А и Б) и
>    `src/audio/` (звук — шаги ядра ЗВ1–ЗВ8, строится, линия звука); файл оболочки, который сейчас правит
>    линия (её вход в `NEXT_SESSION.md`), — сперва сообщение линии; производное
>    генератора — никогда (его пишет только генератор из CSV); `core` — по п. 6. Запертые файлы и шапки таблиц — `tools/core_lock.txt`;
>    снять замок — только владелец, отдельным шагом.
> 2. **Открыто сейчас** (формы стоят): строки `perks.csv` (первым — у 380 тел этажа 6 354 очка
>    перков не на что тратить), `effects.csv`, `conditions.csv`, `quests.csv`, `dialogue_*.csv`,
>    `speech_lines.csv`, `loot_profiles.csv`, `containers.csv`, `transitions.csv`, `craft_*.csv`,
>    места нужды и станции в `interactables.csv`, предметы и мобы ЧИСЛАМИ существующих колонок;
>    модули этажей — словами `tools/module_words.txt`.
> 3. **Ждать формы — не писать и не обходить:** мозги и профессии (М1), аномалии и самосбор (СБ1),
>    фракции (Ф1), звук (ЗВ1), оружие без строки в оружейных таблицах, пси-силы и спец-атаки
>    (Д1б — без них предмет бьёт кулаком), программы кроме костей (С2), слоты населения
>    (З11), вход разговора с навеса (К3), сеть — новые маршруты и узлы в модулях (Р10 исполнена
>    частично: маршрут станет маской, узлы — навесами), новые значения закрытых словарей.
> 4. **Условия:** зелёный `ctest --no-tests=error` ТОГО ЖЕ дерева в ТОМ ЖЕ коммите (у пишущего
>    слота свой worktree и свой build); коммит только из `.md` гонит без `ctest` — ни один гейт
>    `.md` не читает (владелец 2026-12-11: «без полных тестов, когда в этом однозначно нет смысла»); не хватает слова — вопрос ведущему, а не обход;
>    статусы `core-closure.md` §1 и `NEXT_SESSION.md` сдаются ведущему; ссылка между
>    таблицами — по имени строки; тексты игрока — строками с колонкой `ru`; тест не
>    пересказывает число контента (прецедент `9ebf047d`: +10 реплик покраснили вершину).
>    Г4 закрыт (`bf24ca3d`): строка контента счёт проверок `game_test` не двигает (проба —
>    строки в 15 открытых таблиц, счёт тот же), `csv_columns` судит столбцы, а не строки.
>    Сдвинула всё же — тест пересказывает контент: тот же коммит правит число пина в
>    `CMakeLists.txt` (окончание `0 failures` не трогается; после правки — `cmake -S . -B build`)
>    и называет ведущему тест.
> 5. **План по ядру — довод, а не очередь** (владелец 2026-12-10): очередь ядра одна —
>    `markoaudit/plans/basis-cut-2026-12-17.md` (`core-closure.md` — архив в `history/`, живое из
>    него — раздел П очереди, владелец 2026-12-18); план или идея по ядру несётся хозяину ядра обоснованной
>    математически, технически и системно, с проверкой «не решают ли это почти целиком уже
>    существующие системы» (закон базиса). `Docs/` — заметки marko, не план и не канон; линии
>    их не читают, кроме одной сверки каждой новой пачки линией А только на чтение: дыры ядра —
>    кандидатами в `core-closure.md` на слово владельца, ложь о коде — строкой в ответ marko
>    (владелец 2026-12-10, ночь).
> 6. **С ядром работают все (владелец 2026-12-17: «уже ладно, пусть все работают с ядром»; про
>    строку писателя — «снять, всё равно она не работает, и marko лезет в ядро»).** Гейта на
>    автора нет: строка `writer` из `tools/core_boundary.txt` снята, ветки `marko/core-<тема>`
>    не нужны — правка ядра идёт прямо в `main` тем же условием, что любая (п. 4). Судит её
>    чертёж [BASIS.md](BASIS.md) и доска: слить две системы в одну, снести мёртвую дверь, дверь
>    ради теста, литерал вместо строки, легаси — благо; тело коммита несёт числа
>    `python3 tools/code_map.py --numbers` до и после, потолки опускаются до замера. Новая
>    система, новая дверь, новый писатель столбца, новое значение закрытого словаря, новый вид
>    модуля — не правкой, а вопросом владельцу. Повтор кода между модулями этажей по-прежнему
>    благо, не цель чистки.

> **ЛЕСТНИЦА — ЗАКОН ЯДРА (владелец, 2026-12-01) — читать до первого коммита.**
> Архитектура — АЦИКЛИЧЕСКИЙ граф ступеней, снизу вверх: каркас (тор 128³) → материя
> (субвоксели) → поля (и объявление зон) → якорь и физика → пропы → навесы (интерактор,
> свет, заряд, контейнер, дверь) → зоны (их жизнь) → тела (житель, моб, тело с камерой) →
> фракции. Макропоп — соседний столбец, канал к нему только со ступени тел. Ступень знает
> себя и ниже; о верхней не знает НИЧЕГО — включение, тип, вызов, чтение, запись, колбэк
> вверх одинаково запрещены. Наверх — только факт в шину; вниз — дверями; верх называет
> низ. Таблицы, шина и анкета нейтральны; сборщик (модуль этажа, генерация) и оболочка —
> над всем, о них не знает никто. В споре права лестница. Полный текст —
> [CANON.md](CANON.md) S33, перепись и очередь срезов —
> [markoaudit/plans/ladder.md](markoaudit/plans/ladder.md). **Механика для каждого
> коммита:** новый модуль `src/game` — строка в `tools/ladder_rungs.txt` с его ступенью;
> ctest `ladder` краснеет на новом включении вверх, новом члене цикла, чтении матрицы
> фракций снизу (включение вверх ещё и не собирается: `tools/ladder_wall.cmake` даёт единице
> сборки заголовки только её ступени и нижних) и — стенами на нуле, без ведомости — на цикле заголовков во всём `src/`
> и цикле модулей вне `src/game` (пара `.h`/`.cpp` — один модуль); ведомость `tools/ladder_ledger.txt` только тает — срезал исключение,
> вычеркни строку тем же коммитом, а рост — лишь словом владельца. Тот же гейт судит доску ядра
> (`python3 tools/code_map.py --numbers`, 2026-12-15): вызов вверх и цикл вызовов на линкере —
> стены на нуле; двери ядра и лишние писатели столбцов — потолки `GIGA_BOARD_*_CEILING` в
> `tools/check_source_rules.cmake`, число только вниз, подъём — отдельным шагом со словом владельца.

> **ВЕТКА РАЗРАБОТКИ — `main`** (решение владельца 2026-09-13, «возвращение
> короля»). Работаем и коммитим ПРЯМО В НЕЁ. Ветка `torus`, бывшая линией
> разработки с августа, **снесена**: её дерево совпало с `main` на слиянии
> `832796e0`, уникальных коммитов не осталось. Ритуал «main принимает торовую
> линию» умер вместе с ней — принимать больше нечего и неоткуда. По решению
> владельца 2026-10-06 «одна только ветка, main» (`27eff616`) на ОБОИХ
> репозиториях (Jirnyak и TENEVIKS) живёт одна ветка `main` и ни одного тега —
> `gh-pages` и `backup/origin-main-2026-08-06` тоже сняты, теги `marko1olo-*`
> сняты 2026-12-02 в бандл (сверено `git ls-remote`); что снесено и где это —
> [markoaudit/branch-graveyard.md](markoaudit/branch-graveyard.md).
>
> Что из этого следует и о чём НЕ забыть:
> * Гейт теперь стоит ровно там же, где раньше, — в коммите. Отдельной ветки,
>   которая ловила бы работу до общей линии, больше НЕТ, поэтому «соберу и
>   померю потом» перестало быть безопасным: `ctest` зелёный и гейт в том же
>   коммите — единственная защита, которая осталась.
> * Прямой пуш в `main` доступен всем, у кого есть доступ к репозиторию. Защита
>   ветки (обязательный PR) НЕ включена — это настройка GitHub, и включить её
>   может только владелец. Прецедент, почему это важно: `bb62c64a` прилетел в
>   `main` от базы месячной давности, без единого гейта и с понижённым пином
>   (разбор — [markoaudit/plans/marko-vr-pick.md](markoaudit/plans/marko-vr-pick.md)).
> * Работа от базы старше недели требует перебазирования ДО пуша. Месяц
>   расхождения не сливается текстом — он переносится по смыслу.

> **GRAF IRNYAK (KLAUS SCHWAB) ARCHITECTURAL MANIFESTO:**
> - **Feature not based on any fundamental core system = DECLINED.**
> - **All Content is Data-Driven:** Item drops, mob traits, stats, loot tables belong in CSVs (`data/items.csv`, `data/mobs.csv`), never hardcoded `if`-chains.
> - **Ruthless Purge Policy ("Нещадная чистка"):** Cut and delete legacy meshing hacks, multi-colored striping, hardcoded keybindings, and random unintegrated mechanics.
> - **Retro-Pixel / VHS / CRT UI Mandate ("Интерфейс це важно"):** All HUD/ImGui and canvas overlays MUST follow the Soviet-punk service-equipment ("служебная аппаратура") CRT aesthetic from GigaHrush 1 (`taste.md`). No sterile modern flat chrome, zero rounding (`WindowRounding = 0.0f`), phosphor green on near-black CRT alpha background.
> - **v1 is Read-Only Canon:** `C:\hades\gigahrush` (v1) is a read-only aesthetic and architectural reference. All new rules, features, and code MUST be written to `C:\hades\gigahrush2`.

> **gigahrush2 is a universal voxel *core engine*, not a game.** It provides the
> substrate — a toroidal 128³ macro world, 8³ sub-voxel masks, runtime typed
> fields, vector gravity, a level stack, swept-AABB physics, cellular fluid, an
> attachable ECS camera/controller, and a real Vulkan renderer. Gameplay
> (floors, quests, NPCs, items, combat) is layered on top as **modules** and ECS
> systems. Keep the engine core game-agnostic.
>
> **Tokens are unlimited - maximize; do NOT economize.** The owner standing mandate
> (исторический `master_prompt.md` §1.4, перенесено сюда при его удалении 2026-08-23): pour everything into the result.
> Explore deeply, read widely, fan out **many subagents** for read-only research and
> parallel isolated work, and verify thoroughly - never cut a corner or skip a check
> to save tokens. Spend freely on getting it *right*.
>
> What is explicitly **not** capped: reading a doc the task actually touches, research
> depth, subagent fan-out, and verification.
>
> What stays banned is churn, not depth: do not re-read files already in context, do
> not restate large blocks, do not emit change-log prose, stop exploring once you can
> act, and still make the smallest *surgical* edit that solves the task - slow is fast,
> a tight diff is easier to verify, not cheaper. Handing a build, a launch or a visual
> glance to the human is division of labour - they own the runtime loop - not a saving
> measure.
## Working Method — *slow is fast*

Do migrations and large refactors **inline, in small steps, building green after
each one**. Correctness first; speed is a side effect of not backtracking.

- **Never hand a large, interconnected task to an autonomous coding subagent.**
  Subagents are for **bounded, low-risk** work: read-only research, or one
  clearly-scoped isolated file — not multi-file architecture. This bounds what a
  subagent may **write**, not how many you run: read-only fan-out is encouraged
  and uncapped (бывш. `master_prompt.md` §1.4, перенесено выше) — parallel research,
  source and doc reconnaissance, adversarial review of a plan, independent second
  opinions. The lead performs the interconnected edit itself, in verified
  increments. Every assignment states role, why delegated, the files to read,
  owned scope, forbidden scope, output format, and whether edits are allowed.
- **One build owner at a time.** There is a single `build/` (macOS) or
  `build-win/` (Windows) tree, and `glslc` writes SPIR-V into it. Two agents
  building concurrently corrupt each other's artifacts and each other's `ctest`
  results. Serialize the build; parallelize only reading.
- **A subagent cannot close the verification loop.** The human owns the runtime
  and visual check. A subagent reporting "builds clean" is evidence to re-run,
  never proof — the lead re-runs the build itself before repeating the claim.
- **Keep the build green at every step.** Run the build after each edit. Prefer
  additive changes that compile *alongside* the old path until the final
  switch-over.
- **One verified increment per turn.** Land it, build, hand the visual/runtime
  check to the human, then continue. Do not chain many unverified edits.
- **When you must stop, stop GREEN**, and leave a precise written plan so the
  next agent — even a cheaper one — can continue mechanically.

## Hard Rules

- **NATIVE-FIRST (RELAXED BY THE OWNER 2026-08-12).** The default is unchanged:
  edit source files **natively**, one reviewable replacement at a time. The old
  absolute ban on Python/Bash/Node/PowerShell for editing is lifted, on the
  owner's own terms — *"если ты 100% знаешь что этот скрипт поменяет код под
  абсолютным контролем, то можно"*. A script is permitted when **all four** hold,
  and they are the operative test, not the spirit:
  1. **You know exactly what it will change before it runs** — the match is
     anchored and counted, not a loose regex over a whole tree. Assert the hit
     count (`assert s.count(a) == 1`) so a pattern that matches twice, or zero
     times, aborts instead of silently editing the wrong thing.
  2. **The change is mechanical and repetitive** — the same edit at N sites, or a
     move/extract too large to hand-type without transcription error. A one-site
     edit is always native; reaching for a script there is the crutch the original
     rule was about.
  3. **You read `git diff` afterwards** and the build/ctest runs. The script is
     never the evidence; the diff and the green run are.
  4. **The script never enters the tree.** It is scratch, and §YOUR SCRATCH IS NOT
     PROJECT STATE governs it — heredoc it, run it, let it die. A `_patch_*.py`
     committed anywhere is still a compliance failure.

  What the relaxation does NOT license: editing generated files (§The content
  tables are GENERATED still rules), a script that "fixes up" code you have not
  read, or a script whose output you do not diff. The failure this rule was
  written against was never the interpreter — it was **an edit nobody looked at**.
- **YOUR SCRATCH IS NOT PROJECT STATE.** Whatever an agent keeps to think with —
  patch scripts, briefings, progress notes, captured stdout/stderr of a test run,
  pid files, its own config — never enters the tree. `.gitignore` already refuses
  `.agents/`, `appDataDir/`, `.goosehints`, `/Testing/`, root `_*.txt` and
  `shaders/*.spv`; if you invent a new scratch location, add it there in the same
  commit. A commit whose whole content is scratch is not a checkpoint, it is
  litter — and it hides the one real change in the next commit that mixes both.
- **NEVER PIN A FAILING SUITE.** The `PASS_REGULAR_EXPRESSION` counts in
  [CMakeLists.txt](CMakeLists.txt) end in `0 failures`, always. Pinning
  `N checks, K failures` with `K > 0` converts a broken invariant into the
  expected state and the pin stops meaning anything. Fix the failure or delete
  the test with a reason in the commit message; do not enshrine it.
- **КОММЕНТАРИИ В КОДЕ ЗАПРЕЩЕНЫ, КРОМЕ ТРЁХ ОДНОСТРОЧНЫХ (владелец, 2026-12-02,
  по прецеденту timaert `7d05c593`).** Владелец: «говнотесты и засран код протухшими
  комментариями и шапками»; там же, дословно: «эти шапки как и говнотесты —
  накопление мусора и энтропии … они все врут, срут и копятся»; «УЖЕ НЕ РАЗ ШАПКИ
  В КОДЕ ПОРТИЛИ РАБОТУ … И МИНЫ ЛОЖИЛИ». Разрешены три рода, каждый — одна строка:
  (1) вывод числа у константы (§Константы обязаны выводиться); (2) почему такая
  ширина или знак у типа; (3) ловушка — «так, а не иначе, потому что иначе сломается
  то-то». Запрещено всё остальное: шапка файла, пересказ того, что делает код,
  история («здесь стояло», некрологи, даты, номера §/S/шагов, хеши), цитаты, пересказ
  законов, утверждения о чужих файлах («единственный писатель», «no caller»). История
  живёт в git, закон — в CANON, карта — в SKELETON, запрет — стеной компилятора или
  гейтом с её текстом. Замер 2026-12-02: 37 977 строк-комментариев в `src`+`shaders`
  (34 % непустых строк); аудит нашёл 25 лживых мест сверх списка `NEXT_SESSION.md`,
  ложь живёт 96–126 дней: коммит сноса дописывает некролог, но не стирает описание
  в настоящем времени рядом. Не касается сгенерированных таблиц (там комментарий —
  колонка `note` CSV) и директив `// giga-check:`. Срез — скриптом с доказательством
  «поток токенов каждой единицы сборки тот же». Держит храповик `GIGA_COMMENTS` в
  `tools/check_source_rules.cmake`: блок длиннее двух строк, шапка файла, дата/§/S-номер
  и хвост у `#include` — красный без ведомости; счёт строк и хвостов — потолок, число
  только вниз (после среза: 3 695 строк, 3 089 хвостов). Нужна новая строка — сними
  лишнюю. Переносить шапку «дословно» при переезде строк не нужно.
- **ТЕСТЫ МИНИМИЗИРУЮТСЯ; МЕРА ТЕСТА — ПОЛЬЗА (владелец, 2026-12-02, по прецеденту
  timaert M-582).** Почти все тесты написаны агентами — замысел владельца на них не
  распространяется. Тест — свидетель и врёт, как шапка: зелёный `ctest` сам по себе
  ничего не доказывает. Красный тест — вопрос «почему», а не наряд «позеленить»;
  правка кода игры «чтобы позеленело» (порог под замер, ветка под тест,
  «совместимость с сюитой») — худшее. Аудит 2026-12-02: тесты гнут код игры (ветка
  `kIntentNone` «обратная совместимость с suite_faction2», глобальный флаг теста,
  читаемый `rigid.cpp`), один пинил дефект поездки, пока его не нашёл владелец в игре.
  Остаются: гейты (`source_rules`, `ladder`, `row_law` …), `static_assert` в коде
  САМОЙ ИГРЫ, приборы замера и тесты, стерегущие НАЗВАННЫЙ закон или дверь ядра, —
  с уловом в первую очередь. Мир теста рождается дверями игры; число контента тест не
  пересказывает; у параллельных строк свидетель один — по таблице. Новый тест — только
  после обсуждения с владельцем; бесполезный сносится без вердикта, но сперва
  `static_assert` и обходы таблиц из него переносятся в код. Список закрыт храповиком
  `GIGA_TESTS` в `tools/check_source_rules.cmake`: новый файл в `tests/` или новый
  `add_test` — красный; снос вычёркивает строку тем же коммитом *(снос по аудиту
  2026-12-02 идёт шагами)*.
- **No exceptions. No RTTI.** The core is built `-fno-exceptions -fno-rtti`
  (EnTT with `ENTT_NOEXCEPTION`). Do not use `try`/`catch`/`throw`/
  `dynamic_cast`/`typeid`. For type identity without RTTI use the `type_tag<T>()`
  pattern in [src/world/field.h](src/world/field.h).
  **Platform caveat — the Windows build does not enforce this.** MSVC's STL is
  unsupported under `_HAS_EXCEPTIONS=0`, so Windows compiles `/EHsc`; only RTTI
  ports across (`/GR-`). On MSVC the no-exceptions rule is code discipline, not a
  compiler gate: add a `throw` and the macOS build catches it while Windows stays
  green. A green Windows build is necessary, never sufficient for the *compiler*.
  **Gated mechanically since 2026-07-28** by
  [tools/check_source_rules.cmake](tools/check_source_rules.cmake), the ctest
  `source_rules`: a text gate that needs no compiler and so rejects a `throw` on
  both hosts identically. It also covers no-RTTI, the GLM/Eigen ban, and the
  layering rule below. Run it standalone with
  `cmake -P tools/check_source_rules.cmake`. Full platform deviation list:
  [tools/win/README.md](tools/win/README.md).
- **Core stays dependency-free.** `giga_core` (`src/world`, `src/sim`, `src/ecs`)
  must not include SDL, Vulkan, or ImGui. It links only EnTT and ships its own
  math ([src/core/math.h](src/core/math.h)) — no GLM/Eigen. This is what keeps
  the simulation headless-testable and embeddable.
  **Уточнение владельца 2026-08-21 (CANON S16, мир-автомат):** запрет целит в
  РЕНДЕР и платформу, не в вычисления — GPU compute как со-процессор
  мира-автомата объявлен осознанной частью ядра; **headless = «без окна», а не
  «без GPU»** (Vulkan compute без свапчейна обязан работать в тестах). Как это
  слоить, не втаскивая `<vulkan.h>` в `giga_core` (compute-библиотека отдельно,
  ядро видит интерфейс), — решает эпик S16; до него этот пункт действует как
  написан.
- **Render is a pure shell; sim never depends on it.** Rendering is a read-only
  skin over the sim: data flows **sim → render only**, the renderer mutates no
  game state, and the game must stay fully "playable" headless with L3 removed
  (see [render.md](render.md)). Never answer a gameplay question (line-of-fire,
  reachability, visibility) by reading the framebuffer/depth buffer — that lives
  in the sim. Fog, culling, and toroidal placement are render-local; deleting
  them changes pixels, never outcomes.
- **Звук — производная ФИЗИКИ мира, никогда не ввода (владелец, 2026-08-17).**
  Зеркало правила о рендере: ввод порождает только КОМАНДЫ симуляции
  (PlayerCommand: движение, интеракции — камера навешивается на любой entity,
  игрок не особенный), а звук исходит из физических изменений мира — шаги из
  grounded+скорости тела, выстрел/взрыв/попадание из своих сим-событий, всё
  через шумовое поле ([src/game/noise.h] NoiseField → audio) или сим-события.
  Нажатие клавиши само по себе не звучит. Пойманный кейс: шаги игрока
  публиковал особый блок по латеральной скорости без проверки земли — прыжок
  топал в воздухе; закон один в `encumbrance_step`, игрок = NPC. Захотелось
  звук прямо от инпута (UI-клик и т.п.) — это спец-кейс, крайне нежелателен
  и обсуждается с владельцем ДО кода.
- **Always render around the camera.** The world wraps (torus), so every pass
  draws each cell at its **nearest toroidal image** relative to the camera, never
  at fixed absolute coordinates — the camera sits at the centre of a seamless
  shell. Distance fog fades to **black** (not blue) at the `kWorldExtent/2`
  render radius, which is exactly the minimal-image radius, so the wrap seam is
  always hidden. Keep `fog end ≤ kWorldExtent/2` and the clear colour black.
- **Strict Data-Oriented Design (DOD) & ECS Paradigm.** All gameplay features and engine subsystems must follow strict DOD/ECS principles: POD components (zero behavior/virtual functions), pure logic systems iterating over EnTT views (`reg.view<A, B>()`), dense contiguous memory buffers (SoA / flat arrays), zero per-frame hot-path allocations, and linear O(1)/O(N) tick complexity.
- **Performance first.** Favour better algorithms, contiguous (SoA) data,
  EnTT views over pointer chasing. Do not allocate per-frame in hot paths.
- **Native game; CPU is the only scarce resource.** This is a native C++/Vulkan
  desktop game. Treat disk and GPU as unlimited, RAM as ~8 GB, load time as
  unbounded — and the **sim tick as sacred: O(n) in live entities/cells**. Two
  standing consequences (see [performance.md](performance.md)): **(1) dense over
  sparse** — prefer flat, fully-populated arrays/fields to lazily-allocated
  sparse structures; a `128³` field is only 2–8 MB. **(2) bake at load, tick in
  O(n)** — precompute BFS/nav/flow/light maps once at load into flat memory; the
  tick only does O(1) lookups. Never run BFS/A* or worse-than-O(n) work in the
  hot path; when geometry mutates, freeze → re-bake → resume.
- **Data-driven by default.** Adding a cell type / field / monster / loot entry
  / floor module must be one new table entry or one registered field — never an
  `if` chain baked into the engine.
- **The content tables are GENERATED — the CSV is the source.**
  `src/game/item_table.cpp` comes from `data/items.csv` via
  `tools/gen_item_table.py`, and `src/game/mob_table.cpp` from `data/mobs.csv` via
  `tools/gen_mob_table.py`. Edit the CSV and re-run the generator. Never hand-edit
  the generated `.cpp`: GLOB picks it up and compiles it, so the edit looks like it
  worked right up until the next regeneration silently discards it. The reverse
  failure — CSV edited, generator not re-run — is invisible to the compiler, so the
  `source_rules` ctest compares each CSV's row count against the count the
  generated header declares (`kItemCount`, `kMobKindCount` in the generated
  `mob_kind.h` — the `MobKind` enum itself is derived from `mobs.csv` ids) and
  fails on drift. These files are also why `/utf-8` is load-bearing on MSVC — they
  carry Cyrillic name literals; the measured byte counts live once, in §Build.
- **Ссылка между таблицами — ТОЛЬКО ПО ИМЕНИ СТРОКИ (владелец, 2026-12-01).**
  «Смена порядка в контентной табличке не должна влиять на систему»: колонка,
  указывающая на строку другой таблицы, пишет её имя (`id`/`name`), номер —
  производное генератора, неизвестное имя — отказ генерации. Прецедент: числовой
  `props.csv:mat_id` после сноса строк `materials.csv` 2026-09-23 молча сделал
  гранату асфальтовой, а лампы — стальной дверью.
- **The player is not special.** It is simply the body whose brain is the input
  pult (`Controller`). The view is a separate `Camera` entity on an `Anchor` (a
  node of any body or prop, or no anchor at all — free); bodies do not know
  whether a camera hangs on them (`CameraTag` was removed 2026-12-15, Б25 Я2).
  Never hardcode a player singleton; systems operate on whatever entity owns the
  components.
- **`LayerId` (storage slot) ≠ floor number (logical label).** The array slot an
  entity references and the in-game floor number are different concepts; the
  floor number is a mutable label the macro-system assigns and may reshuffle at
  runtime. Do not conflate them. See [floors.md](floors.md).
- **Backend = Vulkan; SDL3 is platform-only.** Rendering targets Vulkan
  (MoltenVK on macOS). SDL3 is window + input + timing only, never the graphics
  API. New GPU code lives in `src/render/`.
- **GLOB is on.** New `.cpp` under `src/{world,sim,ecs}` (core) and
  `src/{app,input,render}` (app) are auto-picked-up via `CONFIGURE_DEPENDS`. New
  `.cpp` under `src/game` is globbed into **`giga_game`** the same way. Do not
  edit `CMakeLists.txt` for individual files.
- **Gameplay macro-systems live in `giga_game` (`src/game`), not `src/app`.** It
  links `giga_core` but **not** SDL/Vulkan/ImGui, so it stays headless-testable
  (`game_test`) and the society sim can run without a GPU. Keep it that way: no
  platform includes in `src/game`. The NPC pool, inventory, event bus, and mob
  table belong here ([npcs.md](npcs.md), [macrosim.md](macrosim.md)).
- **Macrosim is a background module — a game within the game.** The macro NPC
  society sim ([macrosim.md](macrosim.md)) must remain independently runnable and
  testable headless: it reads *up* into the action game (embodiment) but never
  depends on render, input, or the app shell. Don't wire it to the render/present
  path or the 125 Hz sim tick ([src/core/tick.h](src/core/tick.h) — `kSimHz`, the
  one place the rate lives); it has its own coarse clock.

## Toroidal + dimensional invariants

- **x/y/z wrap; W does not.** The 128³ macro grid is a torus on all three
  spatial axes — always normalize coordinates through `wrap_macro` /
  `wrapi` ([src/core/wrap.h](src/core/wrap.h)). Entity *positions* wrap too:
  physics wraps `Transform.pos` into `[0, kWorldExtent)` each step, so the torus
  is real for the agent (fall off any face, re-enter opposite). World-space
  distance math must use `wrap_delta`. The level stack (W, the 4th coordinate)
  does **not** wrap: `above`/`below` return `kInvalidLayer` at the ends.
- **One macro cell ≈ 2 m** (`kCellSize = 2.0`). Speeds/accelerations are real
  m/s over a 256 m (`kWorldExtent`) torus. Don't assume unit cells.
- **One macro cell = 8³ sub-voxels** packed into `kSubMaskWords × uint64_t`.
  Collision tests bitwise against these masks; a fully solid and a half-carved
  cell cost the same to query.
- **Gravity is a vector, not a scalar.** Read it via `world.gravity().at(pos)`;
  never assume −Z.

## File Organization

- One file = one responsibility. Do not split files to satisfy a line count.
- Split at real architectural seams (pure logic vs. Vulkan code, a shared
  utility used by 3+ consumers, a dedicated `*_types.h`).
- Files over ~800 lines should be reviewed; avoid exceeding 1000 unless it is a
  naturally encapsulated module (renderer, generator).

## C++ Style

- C++23. Prefer `std::uint8_t` / `std::int32_t` — never bare `unsigned int`.
- POD components (`struct Foo { int x, y; };`). No virtuals on hot data.
- Headers minimal — forward-declare in headers, include in `.cpp`.
- No global state. Pass `Registry&`, `World&`, `LevelStack&` explicitly.
- Use `constexpr` for tunables; group at top of file.
- Math: use the `vec2/vec3/vec4/mat4` POD helpers in `core/math.h`.

## ECS Conventions (EnTT)

- Components are POD structs in [src/ecs/components.h](src/ecs/components.h).
  Keep them small; split large blobs into separate components.
- Systems are free functions (`*_step(Registry&, …, float dt)`) operating on
  views (`reg.view<A, B>()`). See `src/sim/`.
- Spawning goes through factory functions, never ad-hoc entity construction
  scattered across call sites.
- Tag types carry no data — use `view<Tag>`.

## Build

> **CI (GitHub Actions) не используется и не вернётся (владелец, 2026-12-18: «не используется
> никогда, его больше не будет»).** Единственный гейт — зелёный локальный `ctest` того же дерева в
> том же коммите; зелёный `ctest` значит одну машину (macOS, Release). Платформенное (пин счёта,
> сужение `size_t`, `__builtin_*`) проверяет только сборка на Windows, когда её кто-то запускает.

macOS / Homebrew (primary, and the mechanical enforcer of the no-throw rule) —
see [README.md](README.md) for dependency install:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
ctest --test-dir build -j4 --output-on-failure --no-tests=error
```

**Число после `-j` обязательно.** Генератор здесь — Unix Makefiles, и голое `-j` значит «без
предела»: `make` пускает сотни компиляций `-O3` разом, и машина встаёт. Ставь число
производительных ядер (`sysctl -n hw.perflevel0.physicalcpu`; у владельца 8 из 12). `ctest`
гоняй параллельно: гейты друг от друга не зависят. Замер 2026-12-18 (M2 Pro, Release, LTO):
`ctest` подряд — 186 с, `ctest -j4` — 81 с, все 12 зелёные; из 186 с на `game_test` уходит
76, на `tables_fresh` 52, на `medium_test` 21, на `csv_columns` 19. Правка одного файла
`src/game`: сборка `game_test` — 21 с, перелинковка остальных шести программ — ещё 11 с.

Windows / MSVC + Ninja + LunarG Vulkan SDK — entry point is
[tools/win/README.md](tools/win/README.md), which carries the prerequisites and
the full platform-deviation list:

```bat
tools\win\build.bat                 :: configure + build + ctest, Release
tools\win\build.bat Release fresh   :: wipe build-win\ first
```

Output is `build-win\gigahrush2.exe`; run modes and controls are unchanged.

**CHECK THE BUILD TYPE BEFORE BELIEVING A PERFORMANCE NUMBER.** `build/` keeps
`CMAKE_BUILD_TYPE` in its cache and a rebuild never mentions it, so a tree can sit
in `Debug` (`-g`, no `-O`) for days and every binary built out of it is **~10x
slower** — measured 2026-08-05 on floor 0: 62.2 ms/frame at `-O0` against 5.9 ms
at `-O3 -flto`, identical code. It reads exactly like a regression in whatever
landed last, and it will be blamed on the last diff. Order of operations when
frame time collapses ([performance.md](performance.md) §First question):

1. `grep CMAKE_BUILD_TYPE build/CMakeCache.txt` — and the app now prints
   `[build] optimized` / `[build] DEBUG …` at launch and paints it beside the HUD
   FPS counter, so the answer is on screen.
2. `/usr/bin/sample <pid>` on a running `--shot` — trivial header functions
   (`wrap_macro`, `MacroGrid::mask`) showing up as out-of-line calls through
   DYLD stubs means unoptimized, full stop.
3. Only then read the diff.

Measure per-frame cost by the SLOPE of two `--shot` runs at different `--frames`
(load is ~2.5 s Release / ~21 s Debug and swamps a single run). Never quote a
frame time from one run, and never quote one at all without naming the build type.

Ensure **zero warnings**. Floor modules (`src/game/floors/`) are compiled with `-Werror`
(MSVC `/WX`) since 2026-12-15 — there the law is a compiler wall. That is `-Wall -Wextra -Wno-unused-parameter` on
Clang/GCC and `/W4 /wd4100` on MSVC, applied by the single `giga_target_flags()`
function in the top-level `CMakeLists.txt`; vendored Dear ImGui lives in its own
`giga_imgui` target with default warnings so the policy never has to be relaxed
for third-party code. Treat warnings as errors in review. Shaders
(`shaders/*.vert|frag`) compile to SPIR-V at build time via `glslc`; a GLSL error
surfaces at build time. MSVC also gets `/utf-8`, and it is **load-bearing today**:
the tree does carry Cyrillic literals. Measured by byte count on this CP1251 host
(2026-07-29) — `src/game/item_table.cpp` **6,608** UTF-8 Cyrillic lead bytes,
`src/game/mob_table.cpp` **644**, `src/game/faction.h` **39**; 25 tracked files
under `src`/`tests`/`data` carry some, **~53k** lead bytes in total (`data/items.csv`
alone is 39,288 — quote the per-file figures, not the aggregate, which moves with
every content edit). The flag was originally added as codepage *insurance* and became
mandatory only when those generated tables landed, so keep it for the current
reason, not the original one; the full two-state history is in
[tools/win/README.md](tools/win/README.md) §4 and is not repeated here. Do not
re-litigate either end without measuring.

**Count bytes (`0xD0`/`0xD1` leads); never conclude "no Cyrillic" from a text
search.** That mistake is what put the false "no Cyrillic literals yet" claim in
this file. Instruments differ on this host: `rg '[\x{0400}-\x{04FF}]'` does find
them (446 / 69 / 5 matching lines in the three files above), while
`grep -P '[\x{0400}-\x{04FF}]'` refuses the pattern outright — *"-P supports only
unibyte and UTF-8 locales"*, exit 2 — printing no matches, which reads as "none
found" unless you check the exit status. `/utf-8` also earns its place on a DBCS
host, where a multi-byte comment character can swallow the following quote and
break the parse.

## 🖥️ UI / HUD Aesthetic Mandate ("Интерфейс це важно")

1. **Inheritance from GigaHrush 1 (`taste.md`)**:
   - `gigahrush2` inherits the Soviet-punk "служебная аппаратура" (service equipment), pixel-minimalist horror, and bureaucratic paper/card aesthetic from GigaHrush 1.
   - UI elements must look like rugged diagnostic equipment, forms, punch cards, and CRT monitors.
2. **ImGui Geometry & Styling (`src/render/imgui_layer.cpp`)**:
   - **Zero Rounding**: Strictly `WindowRounding = 0.0f`, `FrameRounding = 0.0f`, `ChildRounding = 0.0f`, `TabRounding = 0.0f`, `GrabRounding = 0.0f`.
   - **CRT Phosphor Palette**: Phosphor green (`#59F266`) text/accents on near-black (`#050A05`) backgrounds with low alpha (`0.88`) so the 3D world bleeds through like an old CRT screen.
   - **Amber Alerts**: Amber (`#F2C740`) for active states, warnings, and drag-drop targets.
   - **Borders**: Crisp rectangular borders (`WindowBorderSize = 2.0f`, `FrameBorderSize = 1.0f`).
3. **Strict Ban on Modern Chrome**:
   - Absolutely no soft glowing casino cards, rounded modern SaaS widgets, or decorative non-functional UI fluff.

## Measure the thing the owner is looking at

Four rounds of "the pipes are still broken" (2026-08-05) were four rounds of
MEASURING THE WRONG NUMBER. Each time the metric was green and the screenshot
was not, and each time the metric was the lie:

- counting FITTINGS and calling it connectivity — an island of two segments
  passes; union-find over the emitted pieces said 5 components, then 90 when the
  key was wrong, then 3 when it was right;
- keying a network node by its ANCHOR cell — a bend inside one cell has two
  faces and therefore two anchors, so a connected corner read as two strangers;
- ray-marching from a piece's CENTRE to prove it touches — a half-link reaches
  into the neighbour's cell, where the ceiling may be higher, so 12 correctly
  clamped pipes read as floating and 967 floating ones once read as fine.

Rules that came out of it, and they generalise past pipes:

1. **Measure the property the complaint names, not a proxy for it.** "Не сеть" is
   connected components. "Висят в воздухе" is the distance from the piece to the
   surface it names as its anchor. "Всё на первом этаже" is a histogram over the
   whole 128³, never a look near the camera.
2. **A metric that passes while the screenshot fails is a BUG IN THE METRIC.**
   Fix it first; only then argue about the code it was grading.
3. **Print the number every run.** A count in the log is what lets the next
   session see a regression as a number instead of as a feeling.
4. **State the acceptance criteria before the fix** (the owner's own form: ЧТО /
   ГДЕ / СИММЕТРИЯ / МОДЕЛЬ / БЮДЖЕТ / ПРОВЕРКА — [problems.md] §11) and make the
   test print exactly those.

## Законы приборов и формы данных (перенесены из SKELETON.md при архивации 2026-12-04)

Жили только в карте кода прозой; полный текст с замерами — `history/SKELETON.md`
(XI–XIV).

- **Приборостроение.** (1) У каждого прибора сторож населения: молча ничего не
  нашедший хуже отсутствующего. (2) До записи «гейт ловит» — негативный и
  положительный контроль. (3) Мутации в обе полярности: храповик, краснеющий только
  на рост, — половина прибора. (4) Стена — только над достигнутым нулём, над долгом —
  храповик; строка храповика — названное решение, молчание решением не является.
  (5) Зелёный `ctest` без кода возврата конфигурации ничего не значит. (6) Ловушки
  CMake: `;` рассыпает список и `MATCHALL`, `\\.` через макрос не доживает.
  (7) Отложка `wired` переживает свою причину — прибор этого не видит. (8) `wired`
  считает место вызова, не достижимость: вызов в `if (false)` проходит.
- **Форма прибора:** ядро разбора в одном файле, дверей две — судящая и правящая;
  второй копии разбора нет.
- **Данные (владелец 2026-10-01):** никаких векторов и ООП в горячих данных — плоские
  преаллоцированные массивы. Закон о том, что внутри структуры, держит ТИП, а не
  греп: `GIGA_ROW`, `GIGA_ROW_BYTES` (`src/core/row_law.h`), `GIGA_PO2`
  (`src/core/po2.h`), `GIGA_TABLE_BY_ENUM` (`src/core/table_guard.h`), `virtual` — стена
  на нуле; судит компилятор на обеих платформах.
- **Сентинель** «нет элемента» — последнее значение типа (`kInvalidNpc`,
  `kInvalidLayer`), не `-1`. `std::rand` запрещён — детерминизм.
- **Сейвы не щадим:** версию бампать без жалости, цена в сейвах — не довод.
- **Рамка выпуска (владелец 2026-09-06):** лифты обязательны, телепорт в демо
  недопустим.
- **Порядок любого реестра долгов** — по тому, что блокирует видимое игроку, а не по
  красоте дерева.

## Workflow Checklist

1. Make the smallest change that solves the problem.
2. Build clean (no warnings) and run `ctest`.
3. New shader → confirm it compiles (glslc runs in the build).
4. Update the relevant system `.md` **only** if you added a real subsystem or
   changed a documented contract; do not document trivial edits.
5. Do not create stand-alone notes / changelogs / "summary of changes" markdown.
   Documentation lives in the per-system docs orchestrated by the README.
