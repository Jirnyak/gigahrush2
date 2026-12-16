# NEON-14B · Отчёт по фиксам UI/UX, Render, Блокнета и чертёж миграции `П4б`

Дата: 2026-12-16 · База: `60f6024f` (`origin/main` + `marko/main`) · Слот: `NEON-14B` (`Gemini 4 Neon`)
Граница: только `shell` и `open` (`tools/core_boundary.txt`), **0 правок** в `core`, `main.cpp`, `inventory_ui.*`, `app_console_cmds.cpp`, `input/*`, `audio/*`, `tools/`, `tests/`, `CMakeLists.txt`.

---

## 1. Сводка исправлений (`ДО → ПОСЛЕ`)

### 1.1. `CANDIDATE-RFC-02 (Q3)` — Наложение «Памятки жильца» на кнопки главного меню (0px overlap)
- **Файлы:** `src/app/app_ui_dispatch.cpp` (`draw_screens`, `##mainmenu` / `##menu_hints`)
- **Корень бага (ДО):**
  - `##mainmenu` центрировался ровно в `(W*0.5, H*0.5)` при `menuPage == 0`.
  - `##menu_hints` создавался с `AlwaysAutoResize` и `SetNextWindowSizeConstraints((0,0), (hintMaxW, H*0.34))`, содержа `BeginTable("##hint_rows", 2, SizingStretchProp)` с фиксированной первой колонкой `170px` и stretch-второй. В ImGui при `minW = 0` и `AlwaysAutoResize` stretch-колонка схлопывалась до ~7 символов, текст переносился на ~15 строк, и памятка наползала снизу прямо на кнопки «Настройки» и «Выход» (1280×800 / 1280×720).
- **Исправление (ПОСЛЕ):**
  - При `menuPage == 0` и активной памятке (`H >= 640`, `W >= 500`) окно `##mainmenu` сдвигается вверх (`y = clamp(H * 0.34, 16 + minWinH * 0.5, H * 0.45)`), и перед `ImGui::End()` фиксируется его реальный нижний край `mainMenuBottomY = GetWindowPos().y + GetWindowSize().y`.
  - `##menu_hints` получает жёсткую ширину `hintW = clamp(W - 32, 380, 700)` через `SetNextWindowSizeConstraints(ImVec2(hintW, 0), ImVec2(hintW, availHintH))` (таблица никогда не сжимается!) и рендерится **только** при `availHintH = (H - 16) - (mainMenuBottomY + 14) >= 150px` — перекрытие с `##mainmenu` математически невозможно (`0px` на любом разрешении и `uiScale`).
  - Ширина колонки клавиш в `##hint_rows` вычисляется по `CalcTextSize` реальных биндов (`clamp(maxKeyW + 18, 120, hintW * 0.38)`).

### 1.2. `RFC-04 (Q3)` — Первое открытие Настроек, Паузы и Верстака (Zero-Clipping с 1-го кадра)
- **Файлы:** `src/app/settings_ui.h`, `src/app/settings_ui.cpp`, `src/app/app_ui_dispatch.cpp`, `src/app/craft_ui.cpp`
- **Корень бага (ДО):**
  - `##mainmenu` и `"Menu"` (Пауза) переиспользовали одно окно с `AlwaysAutoResize` и `minSize = (0, 0)` для всех страниц (`menuPage 0..3`). При переходе в Настройки (`menuPage == 3`) на 1-м кадре `GetContentRegionAvail().x` оставался ~220–240px (от меню), `BeginTabBar` сжимал вкладки в `Экр…/Зв…/Игр…/Упр…/Дос…`, подписи слайдеров резались (`Качество поверх…`, `Ограничение кад…`), а строка VRAM внутри узкого `ProgressBar` перекрывала саму шкалу. Пауза на 1-м кадре могла схлопнуться до 3 из 7 кнопок.
- **Исправление (ПОСЛЕ):**
  - В `settings_ui.{h,cpp}` добавлена функция `float settings_min_content_width()`, измеряющая через `ImGui::CalcTextSize` сумму всех 5 вкладок `kTabs`, самые длинные подписи контролов и кнопку сброса — с учётом текущего `uiScale` и `ImGuiStyle`.
  - В `app_ui_dispatch.cpp` окна `##mainmenu` и `"Menu"` выставляют точные `SetNextWindowSizeConstraints(ImVec2(minWinW, minWinH), ImVec2(maxWinW, maxWinH))` по текущему `menuPage` (при `menuPage == 3`: `minWinW = settings_min_content_width()`, `minWinH = 11 * frameH`; при `menuPage == 0` Паузы: `minWinH = 9.5 * frameH + 2 * padY` — все 7 кнопок с 1-го кадра), а ширина кнопок считается от `CalcTextSize("Продолжить (Слот 8)")` / `"В главное меню"`.
  - В `settings_ui.cpp`:
    - `BeginTabBar("##settings_tabs", ImGuiTabBarFlags_FittingPolicyScroll)` — 0 обрезки табов в `"..."` даже на экстремально узких экранах.
    - `tab_video`: `ctrlW` вычисляется от `availW - maxLblW` (`"Качество поверхностей"` / `"Ограничение кадров"`), шкала видеопамяти переделана на **подпись над шкалой + `%d%%` внутри** (0 наложений!), `"FPS"` заменено на `"кадр/с"`.
    - `tab_accessibility`: вычищен дев-жаргон (`ЭЛТ` вместо `CRT`, `ЭЛЕМЕНТЫ ИНДИКАЦИИ` без `(HUD)`, уточнено описание безопасного режима про мерцание ламп), нижние две кнопки используют `settings_btn_width(...)` и переносятся на новую строку при нехватке ширины.
  - В `craft_ui.cpp`: окно верстака переведено на `ImGuiCond_Appearing` с центрированием и `minW = min(420, maxW)`.

### 1.3. `RFC-03 (Q3)` — Тёмная сцена со спавна (TBDR-безопасный подъём ambient floor)
- **Файлы:** `shaders/volumetric_fog.glsl`, `shaders/raymarch.frag`
- **Корень бага (ДО):**
  - Во всех 4 функциях непрямого/объёмного света (`volumetric_fog.glsl:220,276`, `raymarch.frag:608,700`) стоял `floorTint = vec3(0.014, 0.015, 0.017) * fog_biome_tint(fogFlags)`.
  - Для бетона (`albedo ≈ 0.18`, `ao ≈ 0.65`) в тени без прямого конуса лампы линейная яркость давала `0.18 * 0.015 * 0.65 = 0.00175`, после `filmic_scurve` в `post_pass.frag:42` (`×0.73` в тенях) и `sqrt` → `~9/255` (с виньеткой `~6/255`) — глухой чёрный кадр на спавне `#6 Хрущи`.
- **Исправление (ПОСЛЕ):**
  - `floorTint` синхронно поднят до `vec3(0.036, 0.039, 0.044) * fog_biome_tint(fogFlags)` в `volumetric_fog.glsl` и `raymarch.frag`, силуэтный `rimW` в `raymarch.frag:898` мягко поднят с `vec3(0.010, 0.013, 0.018)` до `vec3(0.016, 0.020, 0.026)`.
  - Расчётная яркость стен в тени поднимается до `15–24/255` — силуэт помещений, дверные проёмы и рельеф плит уверенно читаются со спавна без порчи мрачной советской атмосферы и контраста ламп ДРЛ/ДНаТ (`intensity 2.5..5.8`), и **без изменения `filmic_scurve` / калибровки `prop.frag`**.
  - **Цена GPU (RTX 3060 / Apple M2 Pro TBDR):** **0 дополнительных инструкций, 0 дополнительных регистров, 0 циклов** (изменены только константные векторы).

### 1.4. `GH2-0763` + `safeNoFlicker` (стабильный HUD без прыжков и 0 мерцания)
- **Файлы:** `src/app/hud_ui.cpp` (и аудит `src/app/app_light_bridge.cpp`, `shaders/post_pass.frag`, `shaders/prop.frag`, `shaders/raymarch.frag`, `shaders/volumetric_fog.glsl`)
- **Исправление:**
  - В `hud_ui.cpp` (`draw_health`): индикатор `"· УР. %u (+%u) [%s]"` перенесён в ту же строку через `ImGui::SameLine()` — `BottomLeft` больше не прыгает по высоте при появлении очков прокачки.
  - В `hud_ui.cpp` (`hud_ui_draw` + `begin_slot_window`): `HudSlot::BottomLeft` рисуется **перед** `HudSlot::SpeechFeed`, фактическая верхняя граница `ImGui::GetWindowPos().y - kPad` передаётся напрямую в `SpeechFeed` — реплики и слухи никогда не наезжают на блок виталов при любом `uiScale` (0.75..2.5) и при узком экране `< 680px`.
  - Фиксы `draw_compass` и `draw_hints` из `d0d4758d` сохранены без изменений.
  - Проверены все ветки `safeNoFlicker`: `app_light_bridge.cpp:164,210,233,272` (все 3 вызова `flicker_factor` загейчены на `1.0f`), `prop.frag:43`, `volumetric_fog.glsl:68`, `raymarch.frag:715,902`, `post_pass.frag:102,126,221,231`, `hud_ui.cpp:87,122,131,210,675,782,799,822` — 0 утечек мерцания в Safe Mode.

### 1.5. Исправление 4 плат мини-игр программ ЭВМ (`src/app/app_ui_dispatch.cpp`)
- `draw_tape_bits` + `draw_tape_board`: заменён `GetCursorScreenPos().x` (screen-space!) на `GetCursorPosX()` (window-local), добавлены `PushID(label)` + `PushID(b)` (устранены коллизии ID на одинаковых кнопках `"█"`/`"░"`), починен расчёт `cell` с клампом `[20, 40]`.
- `draw_tuner_board`: 3 канала переведены в `BeginTable("##tuner_ch", 3, SizingStretchSame)` с расчётной шириной кнопок `bw` и кнопкой `"ЗАХВАТ"` по `CalcTextSize` — 0 вылета за пределы окна `460px`.
- `draw_valve_gauge`: подпись `М-1..М-4` рисуется слева через `dl->AddText`, удалён битый хвост `SameLine() + TextUnformatted(label)` справа.
- `draw_valve_board`: 4 манометра и 4 группы кнопок `+`/`-`/`=` переведены в единую 4-колоночную таблицу `BeginTable("##valve_cols", 4, SizingStretchSame)` — каналы 3 и 4 больше не обрезаются.

### 1.6. Аудит и починка Блокнета (`assets/lore/bloknet_board.tsv` + `bloknet_feed.tsv`)
- **Найденный дефект:** 44 разных лор-поста (`8710..8747`, `8790..8801`) в `bloknet_board.tsv` и `bloknet_feed.tsv` имели **совпадающие ID**, из-за чего `bloknet_ui.cpp` (`contains_post_id`) молча отбрасывал 44 поста из `bloknet_feed.tsv` (вести с `#14 Базар`, `#15 Скотобойня`, `#-1 Метро`, `#-2 Реактор` и торговые обмены), а ответы с `parent_id` приклеивались к чужим тредам.
- **Исправление:** 44 конфликтующих ID в `assets/lore/bloknet_board.tsv` перенумерованы в чистый диапазон `8901..8944` с атомарным обновлением `parent_id` и всех `>>ID` внутри файла.
- **Проверка:** `board: 184/184 unique`, `feed: 217 (207 unique, 10 альтернативных live-шаблонов)`, **`cross_dups = 0`**, `missing >>refs = 0`, `orphans = 0`, `dev_jargon = 0`, `invalid UTF-8 = 0`.

---

## 2. Архитектурный чертёж `П4б` — Единый реестр UI-слоёв (готов к 1-коммитной реализации после `П4а`)

> Основание: `markoaudit/plans/core-closure.md:3707-3713` (`П4б`) и `:3731-3750` (`Б26`).
> Ждёт посадки `П4а` (мозг ввода в `src/input/` — ввод камеры/игрока). Как только `П4а` на `main`, следующий чертёж вливается целиком за 1 коммит без единой правки в `core`.

### 2.1. Новый модуль оболочки: `src/app/ui_layers.{h,cpp}` (класс `shell`)

```cpp
namespace giga::app {

enum class UiLayerKind : std::uint8_t {
    Glass  = 0, // Пассивная индикация на экране (HUD-слоты, компас, виталы, прицел)
    Panel  = 1, // Плавающая панель / отладка / мини-игра / консоль поверх игры
    Window = 2, // Модальное игровое окно (инвентарь, крафт, журнал, диалог, лифт, Блокнет)
    Screen = 3, // Полноэкранное состояние (Intro, Menu, Pause, RunOver, Loading)
};

enum UiLayerFlags : std::uint8_t {
    kUiNone          = 0u,
    kUiPersistCfg    = 1u << 0, // сохранять on/off в ui.cfg (заменяет отдельный hud_<id>)
    kUiHideInStereo  = 1u << 1, // гасить в SBS 3D стереопаре
    kUiBlockCrosshair= 1u << 2, // гасит прицел, когда слой активен
    kUiReleaseCursor = 1u << 3, // освобождает курсор мыши (вместо mouselook)
    kUiAllowToggle   = 1u << 4, // доступен в settings_ui и команде `ui <id> on|off|toggle`
};

struct UiLayerEntry {
    const char* id;        // стабильный ключ для `ui <id>` и `ui.cfg`
    const char* label;     // русская подпись в настройках (0 дев-жаргона)
    UiLayerKind kind;
    std::uint8_t flags;
    bool enabled;          // runtime-флаг видимости (для Glass/Panel)
    bool defaultOn;
    bool (*active)(const GameUiDispatchCtx&); // фактическая активность в текущем кадре
    void (*draw)(GameUiDispatchCtx&);         // единый вызов отрисовки
};

// Единая статическая таблица всех UI-слоёв приложения (порядок = Z-порядок отрисовки).
UiLayerEntry* ui_layers(std::size_t& count) noexcept;
UiLayerEntry* ui_layer_find(const char* id) noexcept;
void ui_layers_reset_defaults() noexcept;
void ui_layers_set_kind(UiLayerKind kind, bool on) noexcept; // `ui glass off`, `ui all on`
bool ui_layers_any_with_flag(const GameUiDispatchCtx& ctx, std::uint8_t flag) noexcept;

// Единый цикл отрисовки (заменяет разрозненные if-лестницы в app_ui_dispatch.cpp).
void ui_layers_draw_all(GameUiDispatchCtx& ctx);

} // namespace giga::app
```

### 2.2. Таблица слоёв `kUiLayers[]` (единый SSOT вместо 5 разрозненных флагов)

| Порядок (Z) | `id` | `kind` | `flags` | Поглощает старое состояние |
|---|---|---|---|---|
| 1 | `hud_glass` | `Glass` | `PersistCfg \| HideInStereo \| AllowToggle` | `ctx.showHud`, `--no-hud` (ставит `enabled=false` при старте) |
| 2 | `hud_crosshair` | `Glass` | `PersistCfg \| HideInStereo \| AllowToggle` | `g_elements["crosshair"]` + гейт от `П4а` (`input_brain == Player`) и `!ui_layers_any_with_flag(kUiBlockCrosshair)` |
| 3 | `hud_compass` .. `hud_alerts` | `Glass` | `PersistCfg \| HideInStereo \| AllowToggle` | все остальные 14 элементов `g_elements[]` в `hud_ui.cpp` (через общий адаптер `HudSlot` → `UiLayerKind::Glass`) |
| 4 | `program_boards` | `Panel` | `HideInStereo \| BlockCrosshair \| ReleaseCursor` | `draw_program_boards(ctx)` (4 платы: `tape`, `relay`, `tuner`, `valve`) |
| 5 | `debug_overlay` | `Panel` | `AllowToggle` | `ctx.showDebug` (`F3` / `app_debug_overlay.cpp`) |
| 6 | `win_inventory` | `Window` | `BlockCrosshair \| ReleaseCursor` | `UiWindow::Inventory` (`draw_inventory_modal`) |
| 7 | `win_craft` | `Window` | `BlockCrosshair \| ReleaseCursor` | `UiWindow::Craft` (`draw_craft_modal` + терминал) |
| 8 | `win_journal` | `Window` | `BlockCrosshair \| ReleaseCursor` | `UiWindow::Journal` (`draw_journal_modal`) |
| 9 | `win_elevator` | `Window` | `BlockCrosshair \| ReleaseCursor` | `UiWindow::Elevator` (`draw_elevator_modal`) |
| 10 | `win_conversation` | `Window` | `BlockCrosshair \| ReleaseCursor` | `UiWindow::Conversation` (`draw_conversation_modal`) |
| 11 | `win_bloknet` | `Window` | `BlockCrosshair \| ReleaseCursor` | `ctx.showBloknet` (больше не отдельный bool мимо `UiShell`!) |
| 12 | `screen_intro` | `Screen` | `BlockCrosshair \| ReleaseCursor` | `AppScreen::Intro` |
| 13 | `screen_menu` | `Screen` | `BlockCrosshair \| ReleaseCursor` | `AppScreen::Menu` (`##mainmenu` + `##menu_hints`) |
| 14 | `screen_pause` | `Screen` | `BlockCrosshair \| ReleaseCursor` | `AppScreen::Pause` (`Menu`) |
| 15 | `screen_runover` | `Screen` | `BlockCrosshair \| ReleaseCursor` | `AppScreen::RunOver` |
| 16 | `console` | `Panel` | `BlockCrosshair \| ReleaseCursor \| AllowToggle` | `ctx.showConsole` (всегда поверх `Window`/`Screen`, кроме `Loading`) |

### 2.3. Пошаговая миграция файлов (1 коммит после `П4а`)

1. **`src/app/ui_layers.{h,cpp}` (новый, `shell`):**
   - Определяет `UiLayerKind`, `UiLayerEntry`, `kUiLayers[]`, `ui_layers_draw_all(ctx)`.
   - `ui_layers_draw_all(ctx)`:
     - Пропускает слои с `kUiHideInStereo` когда `ctx.stereoFrame == true`.
     - Вычисляет `hideCrosshair` одной строкой: `ui_layers_any_with_flag(ctx, kUiBlockCrosshair) || !input_brain_is_player(ctx)` (шов с **`П4а`** — если камера не в теле игрока или мозг ввода не игрока, прицел гаснет автоматически!).
     - Гарантирует 1 проход `sync_mouse_capture(ctx, !ui_layers_any_with_flag(ctx, kUiReleaseCursor))` — убирает 9 разбросанных ручных `if (!ctx.showConsole && !ctx.showBloknet) sync_mouse_capture(...)` из `app_ui_dispatch.cpp`!
2. **`src/app/app_ui_dispatch.cpp`:**
   - `draw_game_ui_dispatch(ctx)` сводится к `ui_layers_draw_all(ctx)`.
   - `ctx.showHud` и `--no-hud` инициализируют `ui_layer_find("hud_glass")->enabled` при старте (один источник правды).
3. **`src/app/settings_ui.cpp`:**
   - Вкладка «Доступность» (чекбоксы элементов индикации) и `ui_cfg_load` / `ui_cfg_save` итерируют `ui_layers(n)` с фильтром `(flags & kUiPersistCfg) != 0` вместо прямого `hud_elements(n)`.
   - Сохраняется 100% обратная совместимость с существующими ключами `hud_<id> 0|1` в `ui.cfg` (читаем `hud_<id>` и `ui_layer_<id>`).
4. **`src/app/app_console_cmds.cpp` (после снятия заморозки `П3–П4а`):**
   - Команда консоли `ui <id|glass|panel|all> [on|off|toggle]` + `ui` без аргументов (печатает таблицу слоёв и их текущее состояние `on/off/active`).
   - Автодополнение `complete` возвращает ID из `ui_layers(n)` + `glass`, `panel`, `all`.
5. **Шов с `Б26` (Единый граф диалогов/окон — `markoaudit/plans/core-closure.md:3731-3750`):**
   - После `Б26` каждое интерактивное окно (`Inventory`/бартер, `Craft`/верстак/терминал, `Elevator`, `Bloknet`, `Conversation`) открывается и закрывается через единый граф переходов (`UiWindow` / узел графа `Б26`), а `kUiLayers[]` остаётся **единственным** местом, знающим:
     - какой `UiLayerKind` активен;
     - нужен ли свободный курсор (`kUiReleaseCursor`);
     - гасится ли прицел (`kUiBlockCrosshair`);
     - разрешён ли ввод движения (передаётся в мозг ввода `П4а`).
   - Итог: ноль рассинхрона между `showBloknet`, `showConsole`, `UiWindow`, `AppScreen`, `showHud` и `mouselook` — добавление нового окна в будущем требует **1 строки** в `kUiLayers[]` вместо правки 6 мест в `main.cpp` и `app_ui_dispatch.cpp`.
