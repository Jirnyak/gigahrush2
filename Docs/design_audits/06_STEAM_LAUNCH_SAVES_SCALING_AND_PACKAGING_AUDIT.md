# АУДИТ №06: STEAM LAUNCH, SAVES, UI SCALING & PACKAGING (ТЕХНИЧЕСКИЕ БЛОКЕРЫ РЕЛИЗА И ПЕРВЫЕ 30 МИНУТ РЕФАНДА)

**Дата:** 2026-12-15  
**Статус:** **CRITICAL / NO-GO FOR STEAM EARLY ACCESS & PUBLIC DEMO**  
**Область разбора:** система сохранений и персистенции мира (`app_save_bridge.cpp`, `save_slot.cpp`, `app_floor_io.cpp`, `save.cpp`, `ui_shell.cpp`), масштабирование UI/шрифтов и фокус/курсор (`imgui_layer.cpp`, `inventory_ui.cpp`, `settings_ui.cpp`, `bloknet_ui.cpp`, `hud_ui.cpp`, `app_console_cmds.cpp`, `input.cpp`), настройки ПК/Steam (`vk_swapchain.cpp`, `vk_renderer.cpp`, `post_pass.frag`, `sim/camera.cpp`), холодный старт / `.lvc` / пакование и утечка дев-режима (`main.cpp`, `rebake.cpp`, `material_textures.cpp`, `body_atlas.cpp`, `CMakeLists.txt`, `cmake/GigaPackaging.cmake`, `app_prof_stats.cpp`, `console.cpp`).  
**Границы доступа (`tools/core_boundary.txt`):** в плане тикетов (Раздел 5) задачи жёстко разделены на открытые для оболочки/контента (`shell`/`open`) и требующие допуска ведущего / владельца (`Core RFC` / `src/app/main.cpp`).

> **ВЕРДИКТ:** С текущей сборкой **GigaHrush 2 получит волну технических рефандов в первые 15–30 минут в Steam**. У игрока с кириллическим путём установки или профилем Windows **не загрузятся все 111 текстур материалов и атлас тел** (narrow UTF-8 вместо UTF-16/манифеста в `libktx`). Игрок, нажавший «Новая игра» по занятому слоту, **в 1 клик без подтверждения уничтожает старый прогресс**; игрок, застрелившийся в 3-секундном Alt-Tab (игра не ставится на паузу при потере фокуса!), видит на экране смерти **«Счёт: 0 ₽»** из-за обнуления `player = entt::null` до чтения счёта, а нажав `F5 -> F9`, обнаруживает, что **все убитые враги возродились вокруг заново**. Дистрибутив раздут **585.94 МБ** текстур в `data/textures/`, старт до меню заморожен синхронным CPU-бейком света `lightAsync=false` и транскодингом 111 `.ktx2`, а `soak_log.txt` **включён у всех релизных игроков** и синхронно пишется на диск построчно.

---

## Сводная матрица техблокеров Steam

| Код | Класс | Где горит (`[файл:строка]`) | Что увидит игрок в Steam в первые 30 минут |
| :--- | :--- | :--- | :--- |
| **Sev 1** | **Silent Texture Failure (RU Windows)** | `src/render/material_textures.cpp:831`, `src/render/body_atlas.cpp:245`, `assets/gigahrush2.rc` | Установка в `D:\Игры\Steam\...` -> `ktxTexture2_CreateFromNamedFile` открывает UTF-8 через CP1251 `fopen` -> все 586 МБ PBR-текстур и атлас тел молча отваливаются в сплошной цвет. |
| **Sev 1** | **Экран смерти врёт `0 ₽` + смерть в Alt-Tab** | `src/app/main.cpp:2338, 2364`, `src/app/app_console_cmds.cpp:254-259` | Alt-Tab не ставит игру на паузу -> игрока убивают в фоне -> `player` зануляется раньше `camera_account(..., player)` -> на экране смерти всегда `Счёт: 0 ₽`. |
| **Sev 1** | **Респаун врагов на `F9` + снос слота в 1 клик** | `src/app/app_floor_setup.cpp:94`, `src/app/app_save_bridge.cpp:242, 701, 947, 1101`, `src/app/app_ui_dispatch.cpp:869, 887` | Зачистил комнату, нажал `F5 -> F9`: враги снова спавнятся по `simTick`. Клик по занятому слоту без модалки сносит сейв `remove_all`. Выход в меню перезаписывает `run.sav` через `CleanExit`. |
| **Sev 1** | **Ноль DPI-скейла + клиппинг UI** | `src/render/imgui_layer.cpp:181`, `src/render/inventory_ui.cpp:563`, `src/app/bloknet_ui.cpp:1200`, `src/app/settings_ui.cpp:104` | На 1440p/4K шрифт зацементирован на `15.0f` px без `SDL_WINDOW_HIGH_PIXEL_DENSITY`. На узких окнах (`390x844`) инвентарь (`764px` мин.) и терминал (`640px` мин.) уезжают за экран; на `720p` карточка в инвентаре и `##menu_hints` клипятся/наезжают. |
| **Sev 1** | **Отсутствуют базовые настройки ПК/Steam** | `src/app/settings_ui.cpp`, `src/render/vk_swapchain.h:23`, `src/input/input.h:91`, `src/ecs/components.h:71`, `shaders/post_pass.frag:133` | Нет FOV, чувствительности мыши, Invert Y, VSync в UI (только env `GIGA_VSYNC`), FPS Cap (разряд батареи Steam Deck), Borderless/Windowed/разрешения, гаммы, масштаба HUD, отключения зерна плёнки (`0.009` при выкл. CRT). |
| **Sev 2** | **Фриз до Меню + сбой кэша `.lvc` + `soak_log`** | `src/app/main.cpp:831-866`, `src/app/app_save_bridge.cpp:482, 963`, `src/game/rebake.cpp:568`, `src/app/app_prof_stats.cpp:52` | До Главного Меню грузит 586 МБ KTX2, сидирует мир и синхронно бейкает свет (`lightAsync=false`) для 6-го этажа (даже если игрок загрузит другой!). Промах `.lvc` при любой правке вокселя; `soak_log.txt` открывается/пишется/закрывается на каждой строке у всех релизных юзеров. |
| **Sev 2** | **Утечка читов, дев-биндов и 586 МБ бандла** | `src/game/console.cpp:2320-2444`, `src/app/settings_ui.cpp:40-56`, `data/textures/`, `cmake/GigaPackaging.cmake:16, 164` | В обычных Настройках висит «Полёт сквозь стены» и «Консоль»; команды `god/noclip/tp/give/carve` работают в Release; `data/textures/` весит 585.94 МБ; в бинарь зашиты `GIGA_SHADER_DIR` / `GIGA_TEXTURE_DIR` с машины билдера. |

---

## 1. Сейвы, пермадес, автосейвы и порча прогресса

Анализ цепочки `src/app/app_save_bridge.cpp`, `src/app/save_slot.cpp`, `src/app/app_floor_io.cpp`, `src/app/ui_shell.cpp`, `src/app/app_ui_dispatch.cpp`, `src/game/save.cpp` и `src/app/main.cpp` показывает **фундаментальный разрыв** между архитектурой одного слота `run.sav` и ожиданиями игрока от системного симулятора с лифтами и `F5`/`F9`.

### 1.1. Конфликт `run.sav`: ручной `F5`, автосейвы и ловушка `CleanExit`

1. **Один файл `run.sav` на всё (`app_save_bridge.cpp:206-210, 546-556`, `save_slot.cpp`):**
   - В слоте хранятся только `run.sav` и `floor_<N>.sav`. Нет отдельного канала под QuickSave (`F5`) vs AutoSave (вход на этаж, конец Самосбора, выход).
   - Любой автосейв (`RunStart`, `SamosborEnd`, `CleanExit`, прибытие лифта) **необратимо перезаписывает** ручное сохранение `F5` игрока!
2. **`CleanExit` насильно перезаписывает сейв при выходе в меню и закрытии окна (`app_save_bridge.cpp:1097-1107`, `main.cpp:2746-2753`):**
   - Нажатие **«В главное меню»** в меню паузы (`pauseMenuReturnWanted`) или **клик по крестику окна (`SDL_EVENT_QUIT`)** в состояниях `Playing`/`Pause` принудительно вызывает `save_run_now(..., AutosaveReason::CleanExit)`.
   - *Сценарий рефанда:* игрок случайно сломал ногу / провалился в кислоту / потерял ключевой предмет, пытается выйти в меню или закрыть игру `Alt+F4` / крестиком, чтобы переиграть с последнего хорошего `F5` -> игра **сохраняет уже проваленную позицию поверх его `run.sav`**.
   - Исключение: если выход произошёл во время анимации поездки лифта (`liftRide.phase != Idle`), `CleanExit` в `main.cpp:2749` не вызывается, вместо него срабатывает `land_armed_autosave` (`main.cpp:2754`), дописывающий `rideAutosaveSnap`.
3. **Опасный тайминг `rideAutosaveSnap` — потенциальный Death-Loop (`app_save_bridge.cpp:301, 1224-1234`):**
   - В `arrive_upload` (`L301`) снимок `rideAutosaveSnap` снимается **до** завершения `WaitFresh` (до открытия дверей и первого тика адаптации), а коммитится в `run.sav`, как только завершится асинхронная запись предыдущего этажа (`floor_write_ready()` в `step_lift_ride_machine:1224-1234`).
   - Если этаж назначения встречает игрока мгновенной угрозой (газ/радиация/моб у шахты за время `WaitFresh`), коммит успевает зафиксировать игрока уже на пороге смерти в `run.sav`, и загрузка воспроизводит цикл смерти.

### 1.2. Экран смерти врёт про `0 ₽`, а «пермадеса» фактически нет

1. **Баг «Счёт: 0 ₽» на экране смерти (`main.cpp:2338 vs 2364`):**
   ```cpp
   // main.cpp:2338
   player = entt::null;
   // ...
   // main.cpp:2364
   ds.accountRub = giga::app::camera_account(reg, pool, player);
   ```
   Функция `camera_account` (`app_ui_dispatch.cpp:72-76`) возвращает `0`, если сущность `player` невалидна. Так как `player` обнуляется за 26 строк до снятия `DeathSummary`, **экран смерти в `ui_shell.cpp:77-78` ВСЕГДА показывает `Счёт: 0 ₽`** даже у игрока с миллионами на счету.
2. **Непоследовательная модель смерти (`app_ui_dispatch.cpp:1023-1028`, `ui_shell.cpp:93-106`):**
   - При смерти кнопка `«ПРОДОЛЖИТЬ С СОХРАНЕНИЯ»` активна всегда, если существует `run.sav` (`slot_occupied`). Так как `RunStart` пишет `run.sav` сразу на старте (`app_save_bridge.cpp:783, 1108-1113`), реального пермадеса нет.
   - Но если игрок 25 минут лутал стартовый этаж (до лифта) и не знал про `F5`, смерть откатывает его на `RunStart` (полная потеря прогресса), так как периодического фонового автосейва или автосейва перед опасной дверью/терминалом нет.

### 1.3. Слепой экран слотов, снос прогресса в 1 клик и «вирус» `draft/fresh`

1. **Перезапись слота без подтверждения и ноль удаления (`app_ui_dispatch.cpp:883-894`, `app_save_bridge.cpp:701-706`):**
   - Во вкладке `«Новая игра — выбери слот»` клик по кнопке `«Слот N (перезапись)»` мгновенно взводит `ctx.newRunWanted = true; ctx.newRunWipeSlot = true;` -> `std::filesystem::remove_all(slotDir)`. **Модального окна «Вы точно хотите перезаписать слот N?» нет.** Один промах мышкой — 10-часовой забег стёрт навсегда.
   - Кнопки **удалить слот** в меню нет вообще (заполнено 8 слотов — только перезаписывать, нельзя очистить список).
2. **В меню загрузки нет ни одного байта метаданных (`app_ui_dispatch.cpp:865-875`):**
   - Игрок видит безликий список `«Слот 1»`, `«Слот 2»`... Не выводятся: **текущий этаж, время игры, дата/время сейва, здоровье, баланс, причина сохранения** (`Автосейв лифта` / `Ручное F5` / `Выход`). При 8 слотах (`kMaxSaveSlots = 8` в `app_floor_io.h:19`) отличить один забег от другого невозможно.
   - В меню паузы кнопка `«Загрузить»` (`app_ui_dispatch.cpp:991`) не открывает выбор слота и не просит подтверждения — молча загружает текущий слот.
3. **Запуск игры ставит `draft/fresh` на Слот 1 ДО меню (`main.cpp:832-833`, `save_slot.cpp:168, 263-270`):**
   - При каждом запуске `gigahrush2.exe` ещё до Главного Меню выполняются `slot_recover(1); slot_new_run(1);`. `slot_new_run(1)` создаёт маркер `slot1/draft/fresh`.
   - Если игрок загружает Слот 1 (`perform_load_run`), `slot_continue(1)` удаляет `draft/`. Но если игрок **переключается на Слот 2** или закрывает игру в меню, `slot1/draft/fresh` остаётся лежать на диске. При любом обращении `slot_floor_read(1, floor)` (`save_slot.cpp:168`: `if (is_file(fresh)) return {};`) файл `fresh` заставляет игру игнорировать сохранённые этажи Слота 1.

### 1.4. Что теряется и ломается в персистенции мира и прогона

| Сущность / Состояние | Статус при `F5->F9` / смене этажа | Последствия и `[файл:строка]` |
| :--- | :--- | :--- |
| **Живые враги (`MobRef`)** | **НЕ СОХРАНЯЮТСЯ — ПОЛНЫЙ РЕСПАУН** | В `FloorEntityState` (`save.h:209-215`) есть только `props`, `corpses`, `pickups`, `debris`, `roomDeltas`. И `arrive_refresh` (`app_save_bridge.cpp:242`), и `perform_load_run` (`L947`) зовут `refresh_floor_mobs(..., ctx.simTick)` (`app_floor_setup.cpp:94-125`), уничтожая текущих мобов и спавня новых от `simTick`. Зачистка этажа откатывается на `F9`! |
| **Контейнеры, трупы и разрушения при несовпадении версии / ошибке чтения** | **МОЛЧАЛИВЫЙ СБРОС ЭТАЖА** | `app_floor_io.cpp:265-270`: при любом отказе `floor_file_read` (`kSaveVersion=50`, `kFloorFileVersion=26`, `FloorTableChanged`, `ModuleChanged`, порча CRC) пишется warn в `stderr` и возвращается `false` -> `FloorStreamer::build_world_half` (`floor_stream.cpp:229-234`) **молча перегенерирует девственный этаж**, уничтожая все тайники игрока без уведомления в UI! |
| **Производительность `floor_file_write`** | **Двойная генерация мира** | `save.cpp:2213-2222`: для вычисления delta-файла на каждом сохранении этажа на лету аллоцируется второй `World base` и заново прогоняются `generate_floor` + `floor_apply_rules` + `settle_uniform_pages`! |
| **Рубильники электросети (`NetworkField`)** | **СБРАСЫВАЮТСЯ** | `app_console_cmds.cpp:869-870` переключает `nodes[swId].enabled`, но поиск `network` по `src/game/save.cpp` даёт **0 совпадений** — после загрузки/возврата рубильники забывают состояние. |
| **Посты игрока в Блокнете (`sessionPosts`)** | **СБРАСЫВАЮТСЯ** | Локальный буфер постов в `BloknetUiState` никуда не сериализуется (`save.cpp` — 0 совпадений). |
| **Статистика прогона (`SaveBridge`)** | **АМНЕЗИЯ / РАЗЪЕЗД СЧЁТЧИКОВ** | Поля `playerDeaths`, `samosborCycles`, `samosborDamage`, `containerTake`, `meleeHits`, `deaths`, `crafted`, `scrapped`, `recipesLearned`, `needsHpLost` не сохраняются в `SaveState` (`save.h:258-276`) и не сбрасываются в `perform_load_run` (`app_save_bridge.cpp:906` восстанавливает лишь `kills` и `ledger`). Если загрузить другой слот, тянется старая стата прошлой сессии. |
| **Безопасный спавн после `F9`** | **РИСК ЗАСТРЕВАНИЯ В СТЕНАХ** | `place_body_at` (`app_save_bridge.cpp:981-998`, `save.h:319`) ищет свободную клетку в радиусе `kPlaceRadius = 8`; при провале (`!placed.ok`) игрок остаётся в материи только с сообщением в лог. |

---

## 2. Масштабирование UI, шрифты, разрешения и управление фокусом

### 2.1. Нулевое масштабирование DPI и шрифтовой «гвоздь» в `15.0f` px

- **Отсутствие High-DPI флага окна (`src/app/main.cpp:365-368`):**
  `SDL_CreateWindow("gigahrush2 — voxel core", kWinW, kWinH, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE)` не передаёт `SDL_WINDOW_HIGH_PIXEL_DENSITY`.
- **Один жёсткий размер шрифта (`src/render/imgui_layer.cpp:180-182`):**
  Шрифт растрируется единожды при инициализации в **`15.0f` px** (`AddFontFromMemoryTTF(..., 15.0f, ...)`) без вызова `SDL_GetWindowDisplayScale`, без `io.FontGlobalScale` и без `ImGuiStyle::ScaleAllSizes(...)`.
- **Слепой fallback шрифтов для SteamOS / Steam Linux Runtime (`src/render/imgui_layer.cpp:184-238`):**
  Пока присутствует вшитый `assets/fonts/JetBrainsMono-Regular.ttf`, всё ок. Но при любой ошибке открытия fallback-таблица проверяет Windows-пути (`C:/Windows/Fonts/...`) и два Linux-пути (`DejaVuSansMono`, `LiberationMono`), игнорируя `NotoSans` / `Ubuntu` / пути Arch/SteamOS (`Holo`), которые реально стоят в контейнере Steam Linux Runtime на Steam Deck.

### 2.2. Прогноз вёрстки на 5 целевых разрешениях (по факту пиксельных констант в коде)

| Экран / Окно | `1280x720` (База) | `1280x800` (Steam Deck) | `1920x1080` (FullHD) | `2560x1440` (QHD / 4K) | `390x844` (Узкое окно / Сплит) |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Общий масштаб текста и отступов** (`imgui_layer.cpp:181`) | Нормально (`15px`). | Мелковато для 7" экрана Deck без `FontGlobalScale`. | Мелковато, много пустоты. | **Микроскопический UI** (`15px` на 1440p/4K при 125–200% системного DPI). | Текст ок, но контейнеры окон пробивают экран. |
| **Инвентарь / Лут / Бартер** (`inventory_ui.cpp:563-576, 750`) | Впритык (`1158px` двусторонний). Правая карточка с длинным описанием и бонусами **вылезает вниз за 720px** (нет скролла у всей правой колонки, только `124..140px` у `##itemdoc`). | Влезает впритык, правая карточка при длинных предметах на грани обрезки. | Помещается. | Мелкий, сжимается в центр. | **ПОЛНЫЙ СЛОМ:** `availW = max(540.0f, ...)`, двусторонний режим минимум `16*28 + 260 + 56 = 764px` -> **обрезается с обоих краёв**. |
| **Настройки** (`settings_ui.cpp:104-105`, `app_ui_dispatch.cpp:975-1020`) | В меню паузы/главном меню `AlwaysAutoResize` без `SetNextWindowSizeConstraints` по высоте -> длинные вкладки рискуют упереться в края без скролла. | Помещается. | Помещается. | Очень мелко. | **КЛИППИНГ:** `listW = clamp(..., 440, 580)`, `hintWrap = clamp(..., 380, 520)` + input `220px` + длинные RU-лейблы > `390px`. |
| **Терминал Блокнета** (`bloknet_ui.cpp:960, 1200-1201`) | `86%` = `1100x619`, ок. | `1100x688`, ок. | Ок, но зажат в `1080x740` max. | Крошечное окошко в центре (`1080x740` из `2560x1440`). | **ВЫЛЕЗАЕТ ЗА ЭКРАН:** минимум жёстко зашит `max(640.0f, ...)` x `max(440.0f, ...)`! |
| **Главное меню + Подсказки** (`app_ui_dispatch.cpp:910`) | Впритык (до низа остаётся ~45px зазора). | Ок. | Ок. | Мелкое. | **ОБРЕЗКА И НАЕЗД:** `##menu_hints` с `ImGuiTableFlags_SizingFixedFit` выносит строки >50 символов далеко за `390px`; при высоте `580..640px` `##menu_hints` **перекрывает кнопку «Выход»** в `##mainmenu`. |
| **HUD (4 угла) + Смерть + F1** (`hud_ui.cpp:321-346`, `ui_shell.cpp:37-40`, `app_debug_overlay.cpp:552`) | Углы помещаются; `hud_c` (`y=408`) с длинными алертами тянется вниз. | Помещается. | Слишком мелкий прогресс-бар (`160px` статично). | Едва читаемые углы по краям 27" монитора. | **КОЛЛИЗИЯ:** `BottomLeft` (ЗДР+ЕДА+ВОДА+СОН+ТУАЛЕТ+ПСИ) и `BottomRight` сталкиваются в центре; `death_summary` (`210+210=420px` таблица) и строка `552` в F1 (`156` символов) вылезают за экран. |

### 2.3. Ловушки курсора, `Tab` и фоновая смерть при Alt-Tab

1. **Alt-Tab / сворачивание НЕ ставит игру на паузу (`src/app/app_console_cmds.cpp:254-259`):**
   - На `SDL_EVENT_WINDOW_FOCUS_LOST`, `SDL_EVENT_WINDOW_MINIMIZED` и `SDL_EVENT_WINDOW_HIDDEN` код делает ровно две вещи: `ctx.attackHeld = false; ctx.rmbHeld = false;`.
   - **Никакого перехода в `AppScreen::Pause` не происходит!** Симуляция с тиком `125 Гц` продолжает идти: за 30 секунд ответа в Discord/Steam Overlay игрока может загрызть моб, задушить газ или накрыть Самосбор.
   - При этом `app_console_cmds.cpp:254-259` **не сбрасывает** `SDL_SetWindowRelativeMouseMode`, перекладывая очистку на `input.handle_event(e)` (`input.cpp:111-117`), которая на `L317` вообще **не вызывается**, если `!ctx.input.mouselook() && ImGui::GetIO().WantCaptureMouse`.
2. **Паралич управления по нажатию `Tab` (`src/game/keybind.cpp:124`, `src/input/input.cpp:247`):**
   - Клавиша `Tab` по умолчанию назначена на `"mouselook"` (переключение захвата курсора).
   - Как только игрок жмёт `Tab` (инстинктивно ожидая карту или инвентарь), `mouselook_` становится `false`, а `InputState::build_command` (`input.cpp:247`) проверяет `if (mouselook_ && !pinned_)` для всего движения. **Персонаж перестаёт реагировать на WASD, прыжок и присед**, при этом на экране **нет никакого баннера «Курсор разблокирован — нажмите Tab для возврата управления»**!
   - И наоборот: при открытых дебаг-окнах/оверлеях с `mouselook_ == false` клик по свободному месту экрана не возвращает захват мыши автоматически.

---

## 3. Настройки, графика, звук и доступность

Текущее меню настроек (`src/app/settings_ui.cpp`, `src/app/settings_ui.h`) имеет 4 вкладки (`Управление`, `Интерфейс`, `Видео`, `Звук`), но критически не соответствует минимальному стандарту ПК-релиза и Steam Deck.

### 3.1. Что доступно vs критические пробелы

| Категория | Что уже есть (`settings_ui.cpp`) | Чего не хватает для ПК / Steam (и где зашито в коде) |
| :--- | :--- | :--- |
| **Видео и Дисплей** | Качество поверхностей (`mip skip` 0..2), чтение VRAM, чекбокс «Полный экран» (`SDL_SetWindowFullscreen`), чекбокс ЭЛТ + 3 слайдера (`Скан-строки`, `Виньетка`, `Кривизна`), 3D-стерео (SBS) + IPD. | **1. Нет VSync / PresentMode:** `vk_swapchain.h:23` держит `LowLatencyVsync`, переключение возможно лишь через env `GIGA_VSYNC` (`vk_swapchain.cpp:45-84`).<br>**2. Нет FPS Cap (в игре / в меню / в фоне):** Steam Deck и ноутбуки в меню жарятся без лимита.<br>**3. Нет режима окна (Windowed / Borderless), выбора разрешения, Render Scale и сохранения геометрии окна:** старт всегда `1280x720` (`main.cpp:367-368`).<br>**4. Нет Гаммы / Яркости / Контраста:** `GIGA_GAMMA` зашит при компиляции (`CMakeLists.txt:426-437`), на тёмных этажах (`f5_blame`, `f12_infirmary`) яркость не выкрутить.<br>**5. Нельзя выключить зерно плёнки и хроматику:** даже при `crtEnabled = false` шейдер `shaders/post_pass.frag:124, 133` оставляет 14% виньетки и `grainAmp = 0.009`; хроматическая аберрация (`0.003f`) и `phosphorWash` (`0.04f`) в UI не вынесены. Нишевое `3D-стерео (SBS)` занимает место в главной вкладке Видео. |
| **Камера и Управление** | Переназначение клавиш клавиатуры (`kBindLabels`), сброс клавиш. | **1. Нет FOV:** `Camera::fovY` жёстко зашит на `1.2f` рад (`src/ecs/components.h:71`, `src/sim/camera.cpp:111`, ~68.8° верт. / ~100.7° гориз. при 16:9; на узком окне 390×844 горизонтальный FOV схлопывается до ~34°).<br>**2. Нет чувствительности мыши:** `sensitivity_ = 0.0025f` зашита в `src/input/input.h:91` без сеттера из `UiConfig`.<br>**3. Нет Invert Y:** `input.cpp:251` (`cmd.pitch -= dy * sensitivity_`) без инверсии.<br>**4. Нет настроек геймпада (Deadzone / Sensitivity / Invert):** блокер для Steam Deck.<br>**5. Нельзя переназначить ЛКМ/ПКМ/Колесо мыши** (`app_console_cmds.cpp:301-316`), зато в Настройках торчат **отладочные бинды** (`settings_ui.cpp:40-56`): «Служебная панель», «Консоль», «Полёт сквозь стены», «Полёт: вверх/вниз». |
| **Интерфейс и Доступность** | 12 чекбоксов вкл/выкл угловых элементов HUD, кнопка «Открыть папку журналов» (`SDL_OpenURL`). | **1. Нет масштаба HUD / размера шрифта.**<br>**2. Нет переключателя языка (`ru`/`en`):** вся UI-строка зашита на русском в C++ вопреки `CANON S27.4` (при англоязычном трафике Steam — нулевая доступность).<br>**3. Нет субтитров / визуального индикатора направления звука/опасности** и пресетов контрастности/цветовой слепоты. |
| **Звук** | 3 слайдера громкости (`Общая`, `Эффекты`, `Окружение`). | **1. Нет «Приглушать звук при сворачивании» (Mute on focus loss).**<br>**2. Нет выбора устройства вывода и отдельной громкости речи/UI.** |

---

## 4. Первый запуск, холодный кэш `.lvc`, тёмный вход и пакование под Steam

### 4.1. Холодный первый запуск до Главного Меню и ловушка `.lvc`

1. **Прогрев мира до показа Меню (`src/app/main.cpp:831-866`, `src/app/app_save_bridge.cpp:438-498`):**
   - Прежде чем пользователь увидит кнопку «Новая игра», `main.cpp` последовательно выполняет:
     1. Загрузку и CPU-декодирование UASTC+Zstd **111 KTX2 2K-текстур (`585.94 МБ` на диске)** в `MaterialTextures::init` (`src/render/material_textures.cpp:826-862`).
     2. Сидирование NPC всех этажей (`register_and_seed_modules` -> `seed_all_modules`, `app_save_bridge.cpp:438`).
     3. Полную генерацию стартового этажа (`load_floor_initial`) и запуск **`begin_floor_nav(..., lightAsync = false)`** (`app_save_bridge.cpp:482`).
   - Внутри `RebakeScheduler::start_fresh` (`src/game/rebake.cpp:568-575`) при `lightAsync == false` вызывается **синхронный `bake_light`** на CPU. При пустом кэше `save/lightvis/` на первом запуске из Steam игра **зависает на несколько секунд** до Меню (в т.ч. без регулярной прокачки Windows-сообщений — риск диалога «Программа не отвечает»), а если игрок тут же кликнет «Загрузить игру» (другой слот/этаж), **вся сгенерированная и запечённая работа выбрасывается**, и `perform_load_run` (`app_save_bridge.cpp:963`) повторяет синхронный бейк заново!
2. **Хрупкость и теснота `.lvc` кэша (`src/game/light_vis_bake.cpp:693-712`, `src/app/app_floor_io.cpp:46, 187-234`, `main.cpp:567`):**
   - Ключ `.lvc` хэширует точные массивы `types` + `masks` + лампы. **Любое разрушение или вырезанный воксель на этаже даёт промах `.lvc`** -> при каждом `F9` или возврате на изменённый этаж `start_fresh` (`lightAsync = false` в `perform_load_run`) принудительно заново печёт свет синхронно!
   - `prune_light_vis_cache(..., keep = 16)` удаляет кэши сверх 16 файлов: при игре через 15+ этажей и нескольких слотах старые `.lvc` постоянно вымываются.

### 4.2. «Темнота входа» на этаж и `f12_infirmary`

- При переходе на лифте `SwapUpload` вызывает `arrive_upload(..., /*chunked=*/true)` (`app_save_bridge.cpp:282-286, 1197`) -> `VoxelMirror::upload_entry_begin` (`src/render/voxel_mirror.cpp:848-851`).
- `upload_wholesale_(world, /*darkIdx=*/true)` намеренно зачищает `pageIdx_` значением `kNoPage` (`voxel_mirror.cpp:786-792`), пока `upload_entry_step` порциями по `kBulkStagingBytes = 64 MiB` (`voxel_mirror.h:215`, до 16 кадров при 1 GiB пуле) грузит `pagePool_`. И хотя `WaitFresh` (`app_save_bridge.cpp:1205-1215`) держит двери лифта до `!entry_upload_pending()` и `nav.ready()`, асинхронный свап света `take_light_swap()` происходит в `app_render_frame.cpp:173`.
- Отдельно для `f12_infirmary`: как зафиксировано в [03_WORLD_VISUAL_AND_FLOOR_SOUL_AUDIT.md](file:///C:/gigahrush2/Docs/design_audits/03_WORLD_VISUAL_AND_FLOOR_SOUL_AUDIT.md#L19) и `L63`, на стартовом `--shot` камера `(101, 223, 6.84)` смотрела в глухой пояс под окнами переборки лифта (65% чёрного экрана снизу), а сам этаж имел 685 ламп, усиливающих стоимость холодного бейка.

### 4.3. Кириллица в путях Windows и вшитые пути билдера

1. **Критический баг кодировки `libktx` на Windows (`src/render/material_textures.cpp:831`, `src/render/body_atlas.cpp:245`, `assets/gigahrush2.rc`):**
   - `ktxTexture2_CreateFromNamedFile(path.c_str(), ...)` передаёт **UTF-8** строку (`u8string`) в библиотечную C-функцию `fopen`, которая на Windows без UTF-8 манифеста работает в локальной кодовой странице **ACP / CP1251**!
   - В `assets/gigahrush2.rc:1-54` подключены только `ICON` и `VS_VERSION_INFO` — **нет `<activeCodePage>UTF-8</activeCodePage>`** (и не используется `fopen_utf8` + `ktxTexture2_CreateFromMemory`).
   - *Результат:* у любого русскоязычного/CJK-игрока со Steam-библиотекой в `D:\Игры\Steam\...` движок падает в `[body-atlas] ... атлас вида недоступен` и не загружает ни одной из 111 PBR-текстур.
2. **Вшитые пути сборки (`CMakeLists.txt:613`, `src/render/material_textures.cpp:132`):**
   - `CMakeLists.txt:613` впекает `GIGA_SHADER_DIR="${_giga_spv_dir}"` (абсолютный путь на машине разработчика, например `C:/gigahrush2/build-win/shaders`) в бинарь как fallback.

### 4.4. Вес репозитория / пакета Steam и флаги `GigaPackaging.cmake`

Фактический замер дерева в `C:\gigahrush2`:
- `data/`: **607.08 МБ** (309 файлов), из них **`data/textures/` = 585.94 МБ** (2K UASTC+Zstd `.ktx2` по ~5.33 МБ на карту + `body_atlas.ktx2` ~23.5 МБ), `data/sounds/` = **20.32 МБ**.
- `assets/`: **19.39 МБ** (241 файл), где лежат тяжёлые исходники/промо (`banner.png` 800 КБ, `illust_*.jpg` ~2.5 МБ, `.blend` файлы под `assets/models/props/`) — но в `cmake/GigaPackaging.cmake:123-160` ставятся только `shaders/*.spv`, `data/textures/*.ktx2`, `data/sounds/`, `assets/fonts/JetBrainsMono-Regular.ttf` и `assets/lore/*.tsv` (лишние `.blend` в пакет не попадают, но раздувают git-репо; главная проблема дистрибутива Steam — **585.94 МБ текстур**).
- `gigahrush2_save/`: **36.74 МБ** (17 локальных файлов в корне рабочего дерева).
- `cmake/GigaPackaging.cmake:16-19, 164-167`: `GIGA_RELEASE_PACKAGE` по умолчанию `OFF` (консольное окно `cmd.exe` сзади игры, если забыть флаг на CI), `GIGA_BUNDLE_CRT` по умолчанию `OFF` (если в Steamworks партнёрской админке не проставить VC++ Redistributable, игра не запустится на чистой Windows).
- `CMakeLists.txt:129-133` + `src/app/cpuid_guard.cpp`: жёсткий `/arch:AVX2` (блокирует старые CPU через `MessageBoxW`, осознанное решение команды — нужно честно отразить в минимальных системных требованиях Steam).

### 4.5. Утечка дев-флагов, читов, жаргона и фонового лога `soak_log.txt`

1. **`GIGA_SOAK` включён по умолчанию для всех игроков (`src/app/app_prof_stats.cpp:51-61`, `src/app/app_telemetry.cpp:307-416`):**
   ```cpp
   // app_prof_stats.cpp:52-55
   static const bool on = [] {
       const char* e = std::getenv("GIGA_SOAK");
       return e == nullptr || std::atol(e) != 0;
   }();
   ```
   У каждого игрока в Steam на каждом кадре хитча/застревания/таймера пишется файл `%APPDATA%\TENEVIK GAMES\gigahrush2\soak_log.txt` с **открытием/сбросом/закрытием файлового дескриптора на каждую строку** и без какого-либо лимита размера или ротации!
2. **Читы в Release (`src/game/console.cpp:2320-2444`, `src/game/keybind.cpp:121-127`, `src/app/settings_ui.cpp:40-56`):**
   - `console_register_defaults` безусловно регистрирует `god`, `noclip`, `teleport`/`tp`, `give`, `spawn`, `carve`, `sphere`, `attr`, `perk`, `npc`, `effect`, `goto`, `spawn_test_ball` без `#ifdef GIGA_DEV_BUILD`.
   - Клавиша `~` открывает консоль, `F1` — техно-оверлей с английским жаргоном (`cubeMs`, `Zone bake ms`, `mirror dirty`), заголовок окна равен `"gigahrush2 — voxel core"` (`main.cpp:368`), а в Настройках висит `"Полёт сквозь стены"` и `"Служебная панель"`.

---

## 5. План тикетов `ST-01..ST-10`

Границы правки проверены по `tools/core_boundary.txt` и `Docs/00_CORE_LAW_READ_FIRST.md`:
- **Открытые для роя/оболочки (`shell` / `open`):** `src/app/*` (кроме `main.cpp`), `src/render/*`, `src/input/*`, `shaders/*`, `data/*` (кроме 4 запертых CSV), `assets/*`.
- **Требуют допуска ведущего / владельца (`Core RFC` / `main.cpp`):** `src/app/main.cpp`, `src/game/save.{h,cpp}`, `src/game/rebake.cpp`, `src/game/floor_stream.cpp`, `src/game/console.cpp`, `src/game/keybind.cpp`, `src/ecs/components.h`, `src/sim/camera.cpp`, `CMakeLists.txt`, `cmake/GigaPackaging.cmake`.

### Сводная таблица тикетов

| Тикет | Приоритет | Область доступа | Целевые файлы | Суть работ |
| :--- | :--- | :--- | :--- | :--- |
| **ST-01** | **P0** | `shell` (+ пара `main.cpp`) | `app_ui_dispatch.cpp`, `app_save_bridge.cpp`, `save_slot.cpp` *(+ `main.cpp` RFC)* | Подтверждение перезаписи/удаления слота, метаданные слота, разделение `AutoSave` vs `QuickSave`, запрет перезаписи `run.sav` при `CleanExit` из паузы/крестика по выбору или отдельный `exit_autosave`, снятие ложного `draft/fresh` на слоте 1. |
| **ST-02** | **P0** | `Core RFC` + `shell` | `main.cpp`, `save.{h,cpp}`, `app_save_bridge.cpp`, `app_floor_io.cpp`, `app_floor_setup.cpp` | Фикс `0 ₽` на экране смерти (`main.cpp:2338, 2364`), отмена респауна врагов при `F9`, сохранение счётчиков прогона, состояний рубильников `NetworkField` и постов, бан тихой перегенерации этажа при `floor_file_read` ошибке. |
| **ST-03** | **P0** | `shell` (+ 1 строка `main.cpp`) | `imgui_layer.cpp`, `inventory_ui.cpp`, `settings_ui.cpp`, `bloknet_ui.cpp`, `app_ui_dispatch.cpp`, `hud_ui.cpp`, `ui_shell.cpp`, `app_debug_overlay.cpp` | `SDL_WINDOW_HIGH_PIXEL_DENSITY` + динамический DPI-скейл шрифта/стиля, адаптивные min-width и общий скролл карточки инвентаря/настроек/терминала под `720p`/`Deck 800p`/`1440p`/`390x844`, fallback шрифтов SteamOS. |
| **ST-04** | **P0** | `shell` | `app_console_cmds.cpp`, `input.cpp`, `app_ui_dispatch.cpp` | Авто-пауза при `FOCUS_LOST`/`MINIMIZED`/`HIDDEN`, принудительное снятие relative mouse mode, UX-подсказка при `Tab` без блокировки WASD (или перенос `Tab` из обычного геймплея). |
| **ST-05** | **P0** | `shell` + `Core RFC` | `settings_ui.{h,cpp}`, `vk_swapchain.{h,cpp}`, `vk_renderer.cpp`, `input.{h,cpp}`, `post_pass.frag` *(+ `ecs/components.h`, `sim/camera.cpp` RFC)* | VSync/PresentMode UI, FPS Cap (меню/игра/фон), Windowed/Borderless/Render Scale, сохранение размера окна, Mouse Sensitivity & Invert Y, FOV (Core RFC), Gamma/Brightness, HUD Scale, Mute on Focus Loss, чистое отключение зерна/хроматики при выкл. CRT. |
| **ST-06** | **P0** | `shell` + `open` | `material_textures.cpp`, `body_atlas.cpp`, `assets/gigahrush2.rc` | Чтение `.ktx2` через `fopen_utf8` + `ktxTexture2_CreateFromMemory` вместо `ktxTexture2_CreateFromNamedFile` и добавление UTF-8 манифеста в `.rc` — 100% починка загрузки текстур на кириллических путях Windows. |
| **ST-07** | **P1** | `Core RFC` / `main.cpp` | `main.cpp`, `app_save_bridge.cpp`, `rebake.cpp`, `app_floor_io.cpp` | Не генерировать `startFloor` и не жечь синхронный `bake_light` до выбора «Новая игра/Загрузить» в Меню; живой прогресс-бар с прокачкой OS-очереди; расширение `prune_light_vis_cache(keep >= 64)` и фоновая дозапечка при `F9`. |
| **ST-08** | **P1** | `shell` | `app_prof_stats.cpp`, `app_telemetry.cpp`, `app_save_bridge.cpp` | Перевод `GIGA_SOAK` в opt-in (`== 1`, а не по умолчанию ON), ротация/лимит логов, санитизация спама в `stderr` в релизных сборках. |
| **ST-09** | **P1** | `Core RFC` + `shell` | `console.cpp`, `keybind.cpp`, `settings_ui.cpp`, `app_ui_dispatch.cpp`, `main.cpp` | Гейт `GIGA_DEV_BUILD` на читы (`god`, `noclip`, `tp`, `give`, `carve`), скрытие отладочных биндов («Полёт сквозь стены», `F1`) из обычных Настроек, чистый заголовок окна `"GigaHrush 2"`. |
| **ST-10** | **P1** | `Core RFC` + `open` | `CMakeLists.txt`, `cmake/GigaPackaging.cmake`, `data/textures/` | Аудит и усушка 585.94 МБ текстур, удаление вшитых путей билдера `GIGA_SHADER_DIR`/`GIGA_TEXTURE_DIR`, релизный пайплайн `GIGA_RELEASE_PACKAGE=ON` + VC++ CRT стратегия и тест установки на кириллическую Windows + Steam Deck. |

### Детальная спецификация тикетов

- **`ST-01` (`shell` + парные строки `main.cpp`):**
  - В `app_ui_dispatch.cpp:865-894` добавить модальное подтверждение перезаписи занятого слота (`"Слот N будет перезаписан"`), кнопку удаления слота и вывод метаданных из лёгкого заголовка `run.sav` (этаж, HP, счёт `₽`, время игры, timestamp, тег сохранения).
  - В `app_save_bridge.cpp` разделить слоты на `autosave` (`CleanExit`/лифт/Самосбор) и `quicksave` (`F5`), либо убрать принудительный `CleanExit` поверх ручного сейва при выходе в меню (`L1097-1107`) и закрытии окна (`main.cpp:2746-2753`).
  - В `main.cpp:832-833` убрать безусловный `slot_new_run(1)` на старте до выбора новой игры.

- **`ST-02` (`Core RFC` + `shell`):**
  - В `main.cpp:2338-2364` вычислять `ds.accountRub` и `DeathSummary` **до** `player = entt::null;` (мгновенный фикс `0 ₽` на экране смерти).
  - В `save.h/cpp` и `app_floor_setup.cpp:94` решить персистенцию живых мобов при `F5->F9` (сериализовать `MobRef` + HP + позицию, чтобы `F9` не респавнил зачищенные комнаты).
  - В `app_floor_io.cpp:265-270` при отказе `floor_file_read` возвращать явную ошибку пользователю и не затирать файл этажа перегенерацией; сериализовать `NetworkField::nodes[i].enabled`, посты Блокнета и недостающие счётчики `SaveBridge`.

- **`ST-03` (`shell`, 1 строка `main.cpp`):**
  - Добавить `SDL_WINDOW_HIGH_PIXEL_DENSITY` (`main.cpp:367`) и расчёт `uiScale = clamp(SDL_GetWindowDisplayScale(window) * userHudScale, 0.85f, 2.5f)` в `imgui_layer.cpp`.
  - В `inventory_ui.cpp:563-576`, `settings_ui.cpp:104-105`, `bloknet_ui.cpp:1200-1201`, `ui_shell.cpp:37-40` заменить жёсткие `max(540/640/440)` на `min(availW, ...)`, добавить общий вертикальный скролл в правой карточке инвентаря и `SetNextWindowSizeConstraints` в меню паузы/настроек; скрывать/ужимать `##menu_hints` при коллизии с `##mainmenu`.
  - Добавить системные пути `NotoSans` / `LiberationSans` для SteamOS в `imgui_layer.cpp:214-225`.

- **`ST-04` (`shell`):**
  - В `app_console_cmds.cpp:254-259` при `SDL_EVENT_WINDOW_FOCUS_LOST || MINIMIZED || HIDDEN` во время `Playing` автоматически переводить экран в `AppScreen::Pause` (или настраиваемый режим паузы в фоне) и явно вызывать `input.set_mouselook(false)` + `SDL_SetWindowRelativeMouseMode(window, false)`.
  - Разделить `mouselook` и движение WASD (либо показывать явный оверлей-баннер при разблокированном курсоре по `Tab`, не давая игроку молча «окаменеть»).

- **`ST-05` (`shell` + `Core RFC`):**
  - Расширить `UiConfig` (`settings_ui.h`) и `settings_ui.cpp`: VSync (`PresentPolicy`), FPS Cap (в т.ч. в фоне/меню), режим окна + Render Scale + сохранение размера окна, чувствительность мыши + Invert Y + настройки геймпада, Gamma/Brightness, масштаб HUD, Mute on Focus Loss.
  - В `shaders/post_pass.frag:124-135` полностью обнулять виньетку, зерно плёнки (`grainAmp`) и хроматическую аберрацию при выключении соответствующих тумблеров.
  - Через `Core RFC` вынести `Camera::fovY` (`ecs/components.h:71`, `sim/camera.cpp:111`) в слайдер угла обзора (60°–110°).

- **`ST-06` (`shell` + `open`):**
  - В `material_textures.cpp:831` и `body_atlas.cpp:245` заменить `ktxTexture2_CreateFromNamedFile` на чтение байтов через `fopen_utf8` + `ktxTexture2_CreateFromMemory` (плюс проверка на `app_paths().cpp`).
  - Добавить UTF-8 Windows application manifest (`<activeCodePage>UTF-8</activeCodePage>`) в `assets/gigahrush2.rc`.

- **`ST-07` (`Core RFC` / `main.cpp`):**
  - Убрать генерацию `startFloor` и синхронный `bake_light` до Главного Меню (`main.cpp:831-866`) — показывать лёгкое меню сразу после быстрой инициализации устройства, а загрузку текстур/генерацию этажа выполнять по нажатию «Новая игра»/«Загрузить» с реальным прогресс-баром и циклом `SDL_PollEvent`.
  - Увеличить потолок `.lvc` кэша (`keep >= 64` в `app_floor_io.cpp:46`) и разрешить асинхронное обновление `.lvc` после правок мира без блокировки `F9`.

- **`ST-08` (`shell`):**
  - В `app_prof_stats.cpp:52-55` инвертировать условие `GIGA_SOAK`: включать запись `soak_log.txt` только при явном `GIGA_SOAK=1` или `--prof` (и добавить ротацию / буферизацию вместо открытия файла на каждую строку).

- **`ST-09` (`Core RFC` + `shell`):**
  - Скрыть регистрацию чит-команд (`console.cpp:2320-2444`) под флагом сборки `GIGA_DEV_BUILD` (для публичного Steam-билда — OFF).
  - Убрать отладочные пункты (`Служебная панель`, `Консоль`, `Полёт сквозь стены`, `Полёт: вверх/вниз`) из `settings_ui.cpp:40-56` и дефолтных пользовательских подсказок `app_ui_dispatch.cpp:962`, переименовать окно в `"GigaHrush 2"` (`main.cpp:368`).

- **`ST-10` (`Core RFC` + `open`):**
  - Провести усушку `data/textures/` (585.94 МБ -> пересмотр разрешения/компрессии карт нормалей/шероховатости или 1K профиля для релиза, цель <= 150–250 МБ), очистить `CMakeLists.txt:613` от впекания локальных путей билдера в Release, включить `GIGA_RELEASE_PACKAGE=ON` для CI-артефактов Steam и проверить нативную установку на кириллическую Windows без VC++ Redist и на SteamOS Deck.
