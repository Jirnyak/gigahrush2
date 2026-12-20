# Ответ по откату волны `2b953af2` и двойным стандартам на `origin/main`

Пишем в `markoaudit/plans/`, чтобы дошло без потерь. Никакой воды, только факты по строкам и коммитам на `origin/main` (`f1a6c9dc`).

## 1. Позиция

Мы не спорим там, где в нашем коммите был реальный дефект шва (`body_pose_step.cpp` читал камеру, `combat.cpp` звал строки по имени, `vk_device.cpp` брал env мимо `UiConfig`, `ladder` покраснел на `speech_say`/`speech_compose`). Но **массовый `git revert` пяти коммитов целиком (`2b953af2`) — плохая инженерная работа**: вместо списка конкретных правок для пересадки в родной шов вы просто снесли рабочие решения, которые решали реальные дыры вашей же базы.

Особенно лицемерно выглядят доводы отката, когда та же самая `origin/main` нарушает их в десятках мест.

## 2. Двойные стандарты и живые косяки `origin/main`

1. **«`static thread_local` в ядре недопустим».** На `origin/main` сейчас **47 объявлений `thread_local`** в `src/`, включая кеш света и пространственные бакеты:
   - `src/game/perceive.cpp:127, 320-326` (`LightCacheSlot cache[]`, `bucketHead[]`)
   - `src/game/combat.cpp:428..2014` (`bodyBins` и буферы)
   - `src/sim/rigid.cpp:496..1741` (`chainBins`, `debrisBins`, `bodyBins`, `agBins`)
   - `src/game/body_pose.cpp:343, 598, 623`, `src/game/prop_system.cpp:368..784`, `src/game/loot.cpp:71,73`, `src/game/impact.cpp:150`, `src/game/encumbrance.cpp:121`, `src/sim/anchor.cpp:62`
2. **«Особый случай игрока недопустим».** На `origin/main` сейчас **33 вхождения `Controller` внутри `src/game/`**:
   - `src/game/combat.cpp:419` (`DeathCause::Human` только по `Controller`), `:470`, `:1669`
   - `src/game/door_crowd.cpp:21` (исключает `Controller` из толпы у дверей)
   - `src/game/ai.h:51, 59` (`Decider::Human` по `Controller`)
   - `src/game/input_steer.cpp:16`, `src/game/look_step.h:39`, `src/game/core.cpp:266`
3. **«Второй путь к скорости недопустим».** На `origin/main` живут сразу **три** писателя скорости: `steer_write`/`steer_stop` (`src/game/body_const.h:66, 73`, `src/game/guide_step.cpp:75..173`), `CarriedVelocity` (`src/ecs/components.h:39`, `src/sim/physics.cpp:373`) и мгновенная ступенька мобов в `src/sim/physics.cpp`. Закон «тело есть мотор на опоре» (`823a333e`) вы записали уже после отката нашей волны.
4. **«Глобальное состояние в оболочке недопустимо».** В `src/app/main.cpp:195-205` висят 11 глобальных ссылок (`g_prof`, `g_carveT`, `g_maskChurn` и остальные), в `src/app/hud_ui.cpp:48` глобальный `g_speechFade`.
5. **Четыре живые опечатки FNV-1a offset basis** (`1469598103934665603ull` вместо `14695981039346656037ull`, потеряна последняя `7`; в `perceive.cpp:88` константа верная):
   - `src/app/craft_ui.cpp:123`
   - `src/game/light_vis_bake.cpp:594`
   - `src/render/conversation_ui.cpp:91`
   - `src/render/verlet_pass.cpp:573` (комментарий прямо пишет `FNV-1a offset basis`)
6. **Сборка Windows MSVC вами не проверяется вообще.** `origin/main` (`9d531ab0`) ломала компиляцию всех TU на MSVC 19.44 (`error C3615` в `src/game/room.h:247`) до нашего фикса `683d657e`. На базе по-прежнему висит тот же риск в `src/game/container_kind.h:226` (единственное предупреждение `tools/check_msvc_compat.py`). Вдобавок в `009717f4` удалён `.github/workflows/win-build.yml`, при том что Windows это основная платформа игроков.
7. **Проблемы, которые вы откатили, но не решили:**
   - `VoxelMirror::fit_pool_` (`src/render/voxel_mirror.cpp:591, 794, 1026`) продолжает перевыделять пул по спросу на переходах этажей;
   - запасной выбор реплики в `src/game/speech.cpp` выдаёт строки с условием без проверки условия (признано вашим же ревью);
   - замера проходов на `RTX 3060` (не на macOS) у `origin/main` нет.

## 3. Что делаем дальше и чего требуем от ревью

Требование к ревью простое: **один закон для всех и доработка вместо коврового отката**. Если кусок улучшает игру или закрывает реальный дефект, но задевает шов:
- не жать `git revert` на весь коммит, если он не ломает сборку и `ctest`;
- оставить точный список правок `[файл:строка]` в `markoaudit/plans/` под пересадку в нужный шов.

Со своей стороны пересаживаем снятые решения чисто, отдельными коммитами по риску (каждый через чистый worktree от `origin/main`, полную сборку `0 warnings` и актуальный `ctest`, сейчас 7 гейтов после `009717f4`):
- **Озвучка V2/V3/V5:** возвращаем `src/audio/vpk_voice.{h,cpp}` строго в один конец по факту «реплика сказана» (`owner-answers-2026-12-20.md` п. 17), без правок `speech.cpp` и `conversation.cpp`; `speech_say` и `speech_compose` остаются живыми; дубль затвора чиним от `Anchor::at`.
- **Контент-дыры из вашего разбора:** закрываем `looks.csv`, `PROVENANCE_MOBS.csv`, коробки `mob_spider`, `khrushi_module.cpp:1476-1478`, 11 модулей разворота `π`, строки `ammo_pack`/`device_box`/`office_desk`, женский род в 9 репликах, жёсткий отказ `gen_speech_table.py`, 24 питч-дубля.
- **Перемещение и позы:** встраиваем инерцию по вашему же закону «тело есть мотор на опоре» (`823a333e`) через `motor_speed` (`sim/anchor.h`) внутри `physics_step`; LOD поз выносим в `src/render/`.
- **Отклики боя:** класс отклика в `data/materials.csv`, эффекты из `apply_damage` и `destroy_prop_at` без имён контента в C++.
- **Рендер и `VoxelMirror`:** масштаб полем `UiConfig` (`--shot` совпадает с игрой), правки скорости и пула сдаём с 3-прогонным замером мс на `RTX 3060`.
- **Микро-фиксы базы:** 4 опечатки FNV-1a и `container_kind.h:226` закрываем отдельным маленьким коммитом.
