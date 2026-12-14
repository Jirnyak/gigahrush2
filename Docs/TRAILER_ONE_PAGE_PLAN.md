# 🎯 ПЛАН НА 1 СТРАНИЦУ: ЗОНА АССЕТОВ, ВИЗУАЛА, КОНТЕНТА И ВЫПУСКА ДО ТРЕЙЛЕРА (`HEAD f52c470e+`)

> **Зачем этот файл:** сжатая 1-страничная выжимка, актуализированная под базу `f52c470e` после разбора волны `2026-12-13` (`markoaudit/plans/marko-wave-2026-12-13.md`). Системная очередь ядра живёт только в [markoaudit/plans/core-closure.md](file:///C:/gigahrush2/markoaudit/plans/core-closure.md); детальный боевой план наших Неонов — в [NEON_MASTER_WAR_PLAN_POST_F52C470E.md](file:///C:/gigahrush2/Docs/NEON_MASTER_WAR_PLAN_POST_F52C470E.md). Полный бэклог — в [Docs/release_48_waves/](file:///C:/gigahrush2/Docs/release_48_waves/00_MASTER_48_WAVES_INDEX.md).

---

## 1. РЕАЛЬНЫЕ ФАКТЫ БАЗЫ `f52c470e+` (БЕЗ УСТАРЕВШИХ МИФОВ)
- **Таблицы `data/*.csv`:** `items` `471`, `mobs` `68`, `perks` `253` (потолок `<= 0xFF` в генераторе), `effects` `221`, `conditions` `69`, `materials` `89` (вкл. `rubble_*`), `transitions` `147`, `textures` `37` (2K PBR), `craft_recipes` `107`, `loot_profiles` `91`, `networks` `4` (`power`, `water`, `gas`, `vent`), `speech_lines` `723`, `dialogue_nodes` `137` (`687` строк), `props` `51`, `sounds` `25`, `sound_cues` `21`.
- **Ассеты на диске:** `43` CC0 `.glb`-модели (`assets/models/props/PROVENANCE.csv`, требуются переприём АК/ПМ и правки атласов `acid_barrel`/`water_barrel`/`bed_cot`/`lab_bench`/`medkit` + SHA `bare_bulb`/`sofa`), сегменты тел `resident_f/` и `resident_m/`; `data/sounds/` (`138` WAV + `20` OGG).
- **Ядро, оболочка и этажи:** `main.cpp` **5 153** строк (вынесен в `app_*`, все 31 ветки `--action` снесены до стены `GIGA_ACTIONS=0/0`), `54` слова окна модуля (`tools/module_words.txt`, сеялки ядра снесены в `37b07a60`), **7 игровых этажей** (`#2 depot`, `#3 collector`, `#4 padic`, `#5 blame`, `#6 khrushi`, `#7 boiler`, `#8 archive`), сейв `v50`, этаж `v26`, `ctest 11/11`.
- **Рендер-фундамент:** GPU-куллер (`cull.comp`), `Unified Mega-VBO/IBO`, барьеры `VerletPass`/`GpuMediumPass`, 1-проходный потоковый PNG, регулятор VRAM (`0043a36c`), `MAILBOX`, PID теней, шейдеры вида на базе `1bb05ab4` (`6c2b8f8e`).

---

## 2. ПРИОРИТЕТЫ В НАШЕЙ ЗОНЕ ПРЯМО СЕЙЧАС (ЭШЕЛОН ZETA + ОСТАТОК EPSILON)

1. **Закрыть 5 задач ревью от `marko-wave-2026-12-13.md`:**
   - Переприём АК-47 / ПМ с записью параметров `ingest` в `PROVENANCE.csv`, починка SHA `bare_bulb_atlas.png` / `sofa_atlas.png`, развод `acid_barrel` / `water_barrel`, стальной `bed_cot`, деревянный `lab_bench`, уборка `"FIRST AID"`.
   - Досветка и полная самодостаточная расстановка станций/ящиков модулями `#3 collector`, `#7 boiler`, `#8 archive`, `#2 depot` (после сноса сеялок ядра `37b07a60`).
2. **Вернуть чистую GPU-оптимизацию без просадки M2 Pro и нарушений канона:**
   - Сжать ALU шейдеров (`material_look.glsl`, `prop.frag`, `volumetric_fog.glsl`, `shadow_march.glsl`, `light_grid.comp`), забрать одобренные Линией А `roughness`/нормаль/ACES/TPDF и выжечь чёрные дыры `acid` в `GIGA_LIGHT_SAMPLED` — **строго без 3-го полурезного таргета и без `material_metallic`**.
   - Вынести `RaymarchPass`/`VulkanRenderer` на единые выровненные `VkDeviceMemory` пулы и дорезать `main.cpp` (`5 153 -> <= 3 200` строк) + фикс `--shot`.
3. **Масштабирование этажей (`7 -> 9+` уникальных модулей):** добавить `#9 hydroponics` (био-оранжерея) и `#1 conduit` (глубинный ствол Самосбора) в рамках `module_words.txt`.
4. **Автоматический витринный QA + Windows Steam-упаковка + 90-сек Трейлер:**
   - Расширить `tools/capture_showcase.py` на все открытые этажи, довести автономную `dist/gigahrush2` под Windows (без чёрной консоли), а после посадки `СТ4` и `П2` ядром — снять чистый 90-сек геймплейный трейлер.

---

## 3. КРАТКИЙ РЕЕСТР ЧЕСТНЫХ НАХОДОК ДЛЯ ЯДРА (ОФОРМЛЯЕТСЯ ПО ОДНОЙ `[ФАЙЛ:СТРОКА] + СЦЕНАРИЙ`, БЕЗ ПРИДУМОК)
- Закрыто ядром после нашего прошлого аудита: `prop_wall_yaw` знак нормали, `rubble_*` двойники (`Р14 шаг 6`), мёртвые эффекты перков (`Б8`), `possess` снесён из `README.md`.
- В очереди ядра по нашим/совместным находкам: **`Р19`** (палитра вещества 256 / 8 бит на атом — решает `1 ГиБ` `page-pool` на `F4 Padic`), **`СТ1–СТ6`** (навигация и `StandField` в работе у А и В), **`П2 → П2б → П2в`** (вещь в руке — следующая у А), **звук пробоев/ударов `ЗВ-Н` и эхо по узлам `ЗВ5б`**.
- Если при тестах билда или съёмке сцен ловим реальный баг ядра — оформляем строго по формату владельца: **ровно `[файл:строка]` + `--exec` сценарий воспроизведения + цифра замера** (никакой воды и несуществующих символов).
