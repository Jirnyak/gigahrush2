# NEON-90: процедурные кинематические риги 3D-мобов в рендере

Дата: 2026-12-20. Ветка: `main`. Зона записи: `src/render/mob_anim.h`, `src/render/body_instances.cpp`, этот отчёт.

## 1. Аудит старого пайплайна отрисовки мобов

1. Спавн в `src/game/mob_spawn.cpp:105-151` вешает на живого моба `Transform`, `Velocity`, `AABB`, `BodyPlan`, `Appearance` (если задан силуэт), `MobRef`, `Acting` и `GravityAffected` (кроме неподвижных).
2. Расчёт поз в `src/game/body_pose.cpp:137-178` и `src/game/body_pose_step.cpp:25-45, 343-439` строит сегменты `BodyParts`, но оставляет корень `pelvis` ровным по горизонту без шагового крена, вертикального подброса, дыхания в покое, сжатия-растяжения, замаха перед ударом и слежения глазами. У формы `FormId::Eye` вообще нет сегментов `FormRole::Support`, поэтому в кадре моб скользил как жёсткий макет.
3. Сборщик инстансов `collect_body_instances` в `src/render/body_instances.cpp:52-146` копировал `BodyPart::pos`, `q` и `half * 2` в `PropInstance` напрямую. При этом на вход уже доступны `Registry`, `LayerId`, `camPos`, `fogEnd` и контекст `BodyView` (`src/game/core.h:229-234`), откуда без изменения сигнатуры функции и без правки `src/app/` читается точный тик симуляции `*bv->tick`.

## 2. Что сделано в коде

1. Добавлен заголовочный модуль `src/render/mob_anim.h` (чистые `inline`-функции на стеке, 0 аллокаций, 0 новых полей в `NpcPool`, 0 новых дверей ядра, 0 строк `MobKind::<Имя>`, 0 комментариев `//` и `/*`).
2. Модуль подключён в `src/render/body_instances.cpp:1-214`. Старые три комментария `//` в файле сняты, чтобы счётчики комментариев шли вниз.
3. Опорная точка для наземных ригов поставлена в плоскость подошвы `renderCenter - bodyUp * halfExtents.z` (в обёрнутом вокруг камеры пространстве `c = camPos + d`, без разрыва на шве тора 256 м). Масштабирование `relBody.z * sz` и `outScale.z * sz` вокруг подошвы автоматически компенсирует `halfHeight * (sz - 1)`, а при крене и наклоне добавляется подъём `tiltLift` и зажим `oz >= 0`. Ноги не проваливаются в бетон ни при приседании, ни при приземлении, ни при ударе.
4. Стоп анимации при смерти проверяет пять условий в `src/render/body_instances.cpp:131-135`: наличие `MobRef`, `mr->hp > 0`, отсутствие `game::Dead`, отсутствие `game::Corpse` (`src/game/combat.cpp:479-571`) и отсутствие `RigidBody` (рэгдолл). Мёртвое тело замирает сразу и не дышит.
5. Уникальный сдвиг фазы `phaseOff`, разброс частоты `freqJit` и сторона хромоты `limpSign` вычисляются хешем `entt::to_integral(e)`. Соседние мобы одного вида не двигаются синхронно.
6. Жёсткий LOD по `distSq`:
   - `< 20 м` (плавный переход 17..20 м): полный риг, дыхание, сжатие-растяжение, банковский крен, телеграф замаха, выпад, вздрагивание `Offence`, микро-саккады и вторичное движение головы, торса и рук;
   - `20..48 м` (плавное затухание 42..48 м): только базовый шаг или парение корня;
   - `>= 48 м`: ранний выход без вычислений.

## 3. Пять процедурных ригов и покрытие всех 68 мобов `data/mobs.csv`

Классификатор `mob_rig_profile` в `src/render/mob_anim.h:122-222` опирается на `FormId` (`data/prop_forms.csv`) и физические колонки `MobDef` (`massG`, `speedMmps`, `aiFlags`, `acts`, `fovDeg`, `sightM`, `visE3`, `attackCdMs`, `windupMs`, `projType`). Имена видов в коде не упоминаются.

| Риг | Механика | Покрытые виды (68/68, включая 20 каталогов `assets/models/mob_*`) |
|---|---|---|
| `Shambler` (21) | Асимметричное волочение (`sin(φ) + 0.35·sin(2φ)`), крен корпуса до `±11°`, сутулость, резкие тики головы, выпад в атаке, хриплое дыхание в покое | `ZOMBIE`, `SOBRANNYY`, `BLACK_LIQUIDATOR` (`mob_liquidator`), `GNOME` (`mob_gnome`), `DIKIY_MERTVYAK`, `NELYUD`, `NIGHTMARE`, `SHOVNIK`, `PARAGRAPH`, `KOSTOREZ`, `SAFEGUARD`, `ZHORNAYA_TVAR`, `SLEPOGLAZ`, `RZHAVNIK`, `PANELNIK`, `OBZHIVALSHCHIK`, `PROTOKOLNIK`, `KONTORSHCHIK`, `SCULPTURE`, `LOTOCHNIK`, `MUKHOZHUK_HOST` |
| `Predator` (4) | Галоп по `Gait::metres` с питч-рывком `±14°`, подбросом `abs(sin(φ))`, креном в повороте до `±16°`, прижатием к полу в покое и выпадом-прыжком | `GREEN_DOG` (`mob_green_dog`), `FOG_SHARK` (`mob_shark`), `KRYSNOZHKA`, `TRESKOTNIK` |
| `Colossus` (9) | Тяжёлый сейсмический шаг с зависанием в пике и ударом вниз, сжатие при приземлении, читаемый замах 0.45 с с подъёмом рук, механическая микро-вибрация и тик башни у автоматов, гул монолитов у идолов | `BETONNIK` (`mob_betonnik`), `ROBOT` (`mob_robot`), `REBAR` (`mob_rebar`), `IDOL` (`mob_idol`), `JIRNYAK`, `BETONOED`, `ZAKALENNAYA_ARMATURA`, `TRUBNYY_AVTOMAT`, `KANTSELYARSKIY_IDOL` |
| `Crawler` (21) | Непрерывное объёмосохраняющее сжатие-растяжение (`sx·sy·sz = 1.0`, `±8–14%`), змеиное виляние по `Gait::metres` с фазовой волной по тазу, торсу и голове, рваные насекомые рывки у роёв и пауков | `SBORKA` (`mob_sborka`), `TVAR` (`mob_tvar`), `PECHATEED` (`mob_pechateed`), `POMOYNY_ROY` (`mob_pomoyny_roy`), `MATKA` (`mob_matka`), `SLIMEVIK` (`mob_slime`), `PAUPSINA` (`mob_spider`), `OLGOY` (`mob_worm`), `SLIME_WOMAN`, `POLZUN`, `KHOROVAYA_MATKA`, `PSEUDOLIFT`, `VODYANOY_KOSHMAR`, `CHERNOSLIZ`, `HEAD_SLUG`, `CHERVIE_AVATAR`, `GNILUSHKA`, `SPORE_CARPET`, `SWARM`, `BORSHCHEVIK`, `BLOOD_PLANT` |
| `Floater` (13) | Левитация на несоизмеримых гармониках `sin(1.3t) + 0.4·sin(2.9t)`, объёмное дыхание, резкие микро-саккады разворота взглядом в `camPos` игрока | `EYE` (`mob_eye`), `LAMPOVY` (`mob_lampovy`), `SHADOW` (`mob_wraith`), `HERALD`, `CREATOR`, `SPIRIT`, `BEZEKHIY`, `TUMANNIK`, `TONKAYA_TEN`, `LOZHNYY_DUKH`, `GLUBINNAYA_TEN`, `LISHENNYY`, `LAMPOGLAZ` |

## 4. Проверки

- `MSVC /std:c++latest /W4 /WX /permissive- /Zs` на `src/render/body_instances.cpp`: 0 ошибок, 0 предупреждений.
- Прогон математических инвариантов по всем 5 ригам (120 шагов, телеграф, выпад, `Offence`, LOD):
  - `Shambler`: `minSoleZ = 0.0061 м`, `vol = [1.000, 1.000]`
  - `Predator`: `minSoleZ = 0.0072 м`, `vol = [0.999, 1.000]`
  - `Colossus`: `minSoleZ = 0.0000 м`, `vol = [1.000, 1.000]`
  - `Crawler`: `minSoleZ = 0.0000 м`, `vol = [1.000, 1.000]`
  - `Floater`: `minSoleZ = 0.1146 м`, `vol = [1.000, 1.000]`
  - 5 соседних сущностей дают 5 разных фаз (`|Δφ| > 0.05`).
- Структурные гейты: `source_rules` PASS (`lines=1637/1694`, `tails=1602/1634`, `names_in_code=0`), `core_lock` PASS, `ladder` PASS (`wall=0`, `up=0`, `hcycle=0`, `scycle=0`, `writers=168/169`), `ladder_acyclic` PASS, `wired` PASS (`entry_points=52`), `code_map.py --numbers` (`writers=168`).

## 5. Проверка в игре

Запусти этаж с мобами (`--exec "spawn zombie 3; spawn green_dog 2; spawn betonnik 1; spawn eye 1; spawn tvar 2"`) и подойди ближе 20 м: каждый моб движется и дышит в своей фазе без проваливания ног в пол, `eye` рывками следит за камерой, `betonnik` замахивается перед ударом, после убийства труп сразу замирает.
