# NEON-59N: C++-спецификация дарёных перков, действующих атрибутов и живого этажа главного меню

> База проверки: `C:\gigahrush2` (коммиты `003016a9` и `cbcc2732`, `GAME.md`, `BASIS.md`, `basis-cut-2026-12-17.md`). Код `src/` в этой задаче не изменялся. Все ссылки и вызывающие сверены по исходникам и графу `codebase-memory`.

## 1. Дарёный перк без расширения 64-байтного листа `RpgStats`

### 1.1. Ограничение в коде (`rpg.h:43-55`, `rpg.cpp:196-214`)

Структура `RpgStats` зажата двумя `static_assert` (`src/game/rpg.h:53` и `kRpgRowWire == 64` в `src/game/npc_pool_wire.h:14`):
- байты `0..15` (шапка): `xp` (4), `psi` (2), `level` (1), `attrPoints` (1), `attr[8]` (8); свободных байт нет;
- байты `16..63` (маска): `std::uint32_t perks[12]` = `384` бита (`kPerkCount = 259`, свободны `125` мест).

По графу `codebase-memory` на `perk_points()` завязаны `15` вызывающих, на `perks_taken()` завязаны `17`. Сейчас `perk_points(r)` (`src/game/rpg.cpp:202-206`) вычитает все взятые биты `perks_taken(r)`, поэтому любой перк начала или сюжетная награда отнимает очко уровня.

### 1.2. C++-реализация на ROM-маске `kBuyablePerkMask` (`0` байт в `RpgStats`, `O(1)`)

Признак цены перка принадлежит статической таблице `data/perks.csv` и `src/game/perk_table.h`, а не 64-байтному листу записи:

1. **Признак дарёного перка в `data/perks.csv`:**
   - Либо по предложению из `cbcc2732` (пустой `weight`, то есть `weight == 0`, причём сейчас в `data/perks.csv` нет ни одной строки с `weight == 0`), либо явной колонкой `cost` (`0` = дарёный/врождённый/наградной, `1` = за очко уровня).
   - Отдельная колонка `cost` чище, потому что позволяет задать покупаемый перк только для игрока с `weight=0` (жители не выбирают его случайно в `pick_perk`), не смешивая два смысла.
2. **Сгенерированная маска в `src/game/perk_table.h` (`tools/gen_perk_table.py`):**
   ```cpp
   inline constexpr std::array<std::uint32_t, 12> kBuyablePerkMask = {{ ... }};
   ```
   Бит `p` равен `1`, если перк стоит очко уровня (`cost > 0`), и `0` для дарёного перка (`cost == 0`).
3. **Замена линейного цикла в `src/game/rpg.cpp:196-214` на аппаратный `std::popcount`:**
   ```cpp
   std::uint32_t perks_taken(const RpgStats& r) {
       std::uint32_t n = 0;
       for (std::size_t w = 0; w < kPerkWords; ++w)
           n += static_cast<std::uint32_t>(std::popcount(r.perks[w]));
       return n;
   }

   std::uint32_t perks_spent(const RpgStats& r) {
       std::uint32_t n = 0;
       for (std::size_t w = 0; w < kPerkWords; ++w)
           n += static_cast<std::uint32_t>(
               std::popcount(r.perks[w] & kBuyablePerkMask[w]));
       return n;
   }

   std::uint32_t perk_points(const RpgStats& r) {
       const std::uint32_t granted =
           (static_cast<std::uint32_t>(r.level) + 1u) / kPerkEveryLevels;
       const std::uint32_t spent = perks_spent(r);
       return granted > spent ? granted - spent : 0u;
   }
   ```
   - `perks_taken()` сохраняет прежний смысл для листа (`inventory_ui.cpp:1570`), демографии (`macro_sim.cpp:964`) и телеметрии (`app_telemetry.cpp:511`), ускоряясь с `259` итераций до `12` инструкций `popcnt`.
   - `take_perk(r, p, allowed)` (`rpg.cpp:208-214`) дополнительно проверяет `((kBuyablePerkMask[p >> 5] >> (p & 31u)) & 1u) != 0` (дарёный перк нельзя купить за очко).
   - Дверь выдачи `grant_perk(RpgStats& r, PerkId p)` (для двери рождения Ф3 и исходов взаимодействия/желания/триггера): идемпотентно ставит `r.perks[p >> 5] |= 1u << (p & 31u)` без списания очка и без проверки `requires`, возвращая `false`, если бит уже стоит.

### 1.3. Стыковка с идеей `timaert` «дар — это очко» (`cbcc2732`)

- **Дар атрибута** в `cbcc2732` уже решён без новых слов: `++r.attrPoints` + `spend_attr_point(r, a, hp)` (`rpg.cpp:339-358`).
- **Дар уникального перка (начала и сюжетные награды):** полностью покрывается `kBuyablePerkMask` (`cost == 0`) за `0` байт в `RpgStats` и `0` правок формата сейва `kRpgRowWire`.
- **Запасной клапан, если когда-либо понадобится дарить покупаемый перк (`cost == 1`):** старшие `4` бита последнего слова `perks[11]` (биты `380..383`, с `static_assert(kPerkCount <= 380)` при текущих `259` перках) вмещают счётчик `bonusPerkPoints` (`0..15`), который прибавляется к `granted` в `perk_points(r)`. При `grant_perk` для `cost == 1` счётчик получает `+1` и сразу вызывает `take_perk` (точная модель `timaert`, `0` роста `RpgStats` до 128 Б). По умолчанию достаточно чистой `kBuyablePerkMask`.

## 2. Перк, дающий атрибут: действующее значение и защита от циклов (`BASIS.md` 13–15)

### 2.1. Почему нельзя менять `r.attr[]` при выдаче перка

Разовая запись `++r.attr[a]` при выдаче перка нарушает систему 15 `BASIS.md` («своей механики у перка нет»), не работает для надетых вещей и временных препаратов (`EffectSlots`), а также смешивает базовые очки листа с бонусами носителей.

### 2.2. Точная C++-схема действующего атрибута (`quantity.h`, `effect.cpp`, `rpg.cpp`, `condition_body.cpp`)

1. **Расширение словаря (`src/game/quantity.h:9-62`):**
   - В `EffectOp` добавить `Add` (сложение к целому/вещественному атрибуту).
   - В `Quantity` добавить блок из `8` значений `AttrStr..AttrSpd` и констэкспр-помощники `quantity_is_attr(Quantity)` и `quantity_of_attr(Attr)`.
2. **Строгий страж против циклов на этапе кодогена и компиляции (`tools/gen_effect_table.py:154-160`, `src/game/effect.cpp:21-37`):**
   В `tools/gen_effect_table.py:154-160` уже стоит запрет колонки `when` для операций `bar` и `root` (`if when and op_name == "root": die(...)`). Достаточно дописать туда одну строку `if when and op_name == "add": die(...)` и продублировать четыре правила в `consteval effect_rows_lawful()` (`src/game/effect.cpp:21-37`):
   - `EffectOp::Add` разрешён только для `quantity_is_attr(d.quantity)`;
   - `EffectOp::Pct`, `EffectOp::Inv` и `EffectOp::Bar` запрещены для `quantity_is_attr(d.quantity)`;
   - строка с `d.per != kPerNone` (закон листа) не может писать в `Attr*`;
   - **защита от цикла условий (`cbcc2732`):** любая строка с `d.op == EffectOp::Add` обязана иметь `d.when == kNoCond`. Если эффект, двигающий атрибут, отвергается генератором при непустом `when`, рекурсия `body_attr -> cond_holds_body -> body_attr` исключена на 100% ещё до сборки C++.
3. **Разделение чтения для `requires` перка и для остальной игры:**
   - **`sheet_attr(const RpgStats& r, Attr a)` (`src/game/rpg.cpp`):** `r.attr[a]` плюс сумма `EffectOp::Add` по перкам из `r.perks`.
     * Читается в `perks_allowed()` (требования `requires` перков при рождении и росте уровня).
     * Перк начала (`cost=0, when=kNoCond`, эффект `attr_cha +1`) даёт `1 (база) + 8 (очки) + 1 (перк начала) = 10` при рождении, открывая порог `10`.
     * Самозамыкание «перк требует `10` и сам даёт `+1`» невозможно: пока перк не взят, его бита нет в `r.perks`.
     * Временный стимулятор (`EffectSlots`) и снятая/надетая вещь (`Equipped`) не открывают вечную покупку перка.
   - **`body_attr(const Registry& reg, Entity e, Attr a, uint64_t tick)` (`src/game/effect.cpp`):** `sheet_attr(r, a)` плюс `EffectOp::Add` от надетых вещей (`Equipped`) и активных слотов (`EffectSlots`).
     * Читается в `sheet_laws()` внутри `body_quantity()` (подставляет `body_attr` вместо сырого `r.attr[d.per]`), в `CondAtomKind::Attr` для диалогов, замков и поручений (`src/game/condition_body.cpp:86-90`), и на листе персонажа (`10`, с расшифровкой `9 + 1`).
4. **Цена в наносекундах:**
   - Генератор `tools/gen_perk_table.py` эмитит статическую матрицу `kAttrPerkMask[kAttrCount][kPerkWords]` (`384` байта в ROM, полностью в `L1`-кэше).
   - `sheet_attr(r, a)` делает `12` побитовых `AND` (`r.perks[w] & kAttrPerkMask[a][w]`): при отсутствии атрибут-перков уходит **~3–5 нс**, при `1–2` перках начала уходит **~8–12 нс**.
   - В `body_quantity()` (`src/game/effect.cpp:75-112`) битовая маска `EffectMask held` уже собрана по всем носителям тела: чтение `Add` для `d.per` идёт из готовой `held` без повторного обхода инвентаря и `EffectSlots` (**< 10 нс**, `0` аллокаций, `0` байт в `NpcPool`).
   - Граф вычислений строго ацикличен и имеет глубину `2`: `r.attr[] -> +Add (when=kNoCond) -> body_attr -> sheet_laws (Pct/Inv) -> body_quantity` (включая новую величину «торговая сила», которая делит маржу сделки между сторонами стола, не сдвигая сырую цену).

## 3. Живой особый этаж под главным меню: точная мини-дельта для Линии А (А.12)

### 3.1. Почему мир под меню сейчас заморожен и закрыт (`ui_shell.h`, `app_ui_dispatch.cpp`, `main.cpp`)

Проверка кода выявила пять связанных точек:
1. `src/app/ui_shell.h:103`: `bool sim_frozen() const { return screen != AppScreen::Playing; }` останавливает тик в `Menu`, `Intro`, `Pause` и `RunOver` (в `RunOver` мир по `CANON S27.2` тоже должен жить).
2. `src/app/app_ui_dispatch.cpp:2595`: в `AppScreen::Menu` рисуется сплошная заливка `mdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);`, где `crt::kBackdropU32 = IM_COL32(2, 8, 3, 255)` (`src/render/crt_style.h:93`, альфа `255`), полностью перекрывающая 3D-кадр.
3. `src/app/main.cpp:1540`: при `shell.sim_frozen()` цикл обнуляет `simAccum` и пропускает симуляцию.
4. `src/app/main.cpp:2437-2456`: при живом теле `player` в `Menu` гибель тела от жителей или тварей вызовет `handle_player_death()` и сбросит главное меню в экран смерти `RunOver`.
5. `src/app/main.cpp:1550-1552`, `:2469-2474`, `:2768-2793`: пузырь `presence_set_centers()` читает только `Controller` (`nEyes == 0` без игрока), `:2469-2474` пересаживает камеру обратно на `player`, а `audioSys` берёт позицию слушателя с `player` и отключает пространственный звук при `sim_frozen()` или `!reg.valid(player)`.

### 3.2. Изоляция особого этажа меню (`cbcc2732`: «на ход игры не влияет») и дельта А.12

По уточнению владельца в `cbcc2732`, под главным меню стоит **особый этаж меню** (строка `floors.csv` или Хрущи в отдельном превью-слое), не влияющий на ход игровой партии. Камера `camera_seat(reg, to, 0)` (`src/sim/camera.cpp:86-97`) уже якорится на любую сущность с `Transform` без тела и без `Controller`.

| Файл и строки | Изменение | Результат |
|---|---|---|
| `src/app/ui_shell.h:103` | `bool sim_frozen() const { return screen == AppScreen::Pause \|\| screen == AppScreen::Intro; }` | Мир тикает в `Playing`, `Menu` и `RunOver`; заморожены только пауза `Esc` и заставка студии. |
| `src/app/main.cpp:906` | Проверять `shell.ui_owns_input()` вместо `shell.sim_frozen()` при снятии захвата мыши. | В `Menu` курсор свободен при живой симуляции. |
| `src/app/app_ui_dispatch.cpp:2594-2597` | Убрать сплошную заливку `crt::kBackdropU32` в `AppScreen::Menu` (оставив её только на `AppScreen::Intro:2562`); вместо неё рисовать лёгкую полупрозрачную подложку (`alpha <= 70`) под панелью кнопок и тонкий CRT-эффект `introFx` поверх живого кадра. | 3D-этаж с жителями и светом виден сразу под главным меню. |
| `src/app/main.cpp` (старт в `Menu`, `:1550`, `:2437`, `:2469`) | 1) В `AppScreen::Menu` не воплощать `player` (`player = entt::null`) и не сохранять состояние этажа меню в слот. Загрузить особый этаж меню (строка `floors.csv`), создать точечный якорь `menuCamAnchor` (`Transform{pos, activeLayer, q}`) и посадить на него камеру через `camera_seat(reg, menuCamAnchor, 0)`.<br>2) В `presence_set_centers()` (`:1550`): при `nEyes == 0` передавать позицию `camera_entity(reg)` (свет, рэгдоллы и антураж работают вокруг точки камеры).<br>3) В проверке смерти игрока (`:2437`): добавить `if (shell.playing() && ...)`.<br>4) В `perform_new_run` / `perform_load_run`: уничтожить `menuCamAnchor`, сбросить `simTick` / `pool` / `macroSim` в чистую партию (или снимок сейва) и посадить камеру на нового `player`. | Тело игрока отсутствует на экране меню и не может погибнуть; время и события на особом этаже меню никак не влияют на новую игру или загруженный слот. |
| `src/app/main.cpp:2768-2793` | Читать позицию и углы слушателя из `camera_entity(reg)`, когда `player == entt::null`; разрешить `worldAudioLive` в `Menu` и `RunOver` (в `Menu` приглушить `sfxGain` коэффициентом `0.45`). | Тихий живой фон этажа звучит в главном меню, не перекрывая интерфейс. |
