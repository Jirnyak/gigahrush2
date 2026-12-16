# RFC 18 · GH2-0993 · Бросок банки-приманки (`NoiseSource::Decoy`) и канистр с проливом (`fill_mat`)

**Слот:** Q7 (core-rfc-b), волна 1 · **Режим:** READ-ONLY · **Дата:** 2026-12-16
**Адресат:** владелец / линия ядра (`CANON S34`) — механика-дыра, все части лежат в репо, соединения нет

## Суть

Механика из брифа (бросил банку — ложный шум; бросил канистру — пробил стенку,
разлилось содержимое) собрана в репо из готовых частей **на 4/5** — а единственного
соединения нет. Часть слов существует, издателя нет.

## Что уже есть (все `[файл:строка]` на `856e88a`)

| Часть | Где | Факт |
|---|---|---|
| Источник шума `Decoy` | `src/game/noise.h:14-25` | `enum class NoiseSource { … Decoy, Count }` |
| Имя источника | `src/game/noise.cpp:124` | `case NoiseSource::Decoy: return "decoy";` |
| Строка звука банки | `src/game/sound_table.h:167-168` | `can_clatter`: 76 дБА на 1 м, **ref_j = 5 Дж** (0.35 кг при 5.3 м/с), 3 WAV |
| Предмет банки | `data/items.csv:253` | `noise_can` («Шумовая банка»), теги `counterplay\|decoy\|noise`, деск «дать короткий ложный шумовой след» |
| Канистры с наполнением | `data/props.csv:40-43` | `acid_canister` (fill `acid` 25.6), `fuel_canister` (`fuel` 16), `napalm_canister`, `toxic_canister`; банки `tin_can` (`:54`), `food_can` (`:71`) |
| Механика пролива пропа | `src/game/combat.cpp:705,778` | `pour_matter` при смерти/взрыве пропа — «разбил бочку — течёт вода» |
| Пробой стены ударом | `src/game/impact.cpp:122-135` | `shell_impact_power` (энергия удара → HP, `kImpactHpPerJoule`) + `shell_breaks_on_impact` по твёрдости |
| Энергия удара тела | `src/game/impact.cpp:55-65` | `0.5·kg·v²` с порогом `kImpactFreeSpeed` (у мобов/NPC) |

## Чего НЕТ — три разрыва

1. **Бросить банку нельзя.** `player_throw_step` пропускает не-взрывчатое:
   `src/game/combat.cpp:1559` — `if (!def || !ranged_is_explosive(*def)) continue;`,
   а `ranged_is_explosive` (`src/game/ranged_table.h:52-54`) — это `thrownPropId != 255`.
   В `data/weapons_ranged.csv` строка броска есть только у `grenade` (строка 31);
   у `noise_can` (`items.csv:253`) ranged-строки нет → `ranged_for_item` = nullptr
   → предмет молча не бросается.
2. **`Decoy` никто не издаёт.** Единственные издатели шума — `impact_sound`
   (`src/game/impact.cpp:67-108`, издаёт только строки `kMaterialImpact`,
   `sound_table.h:273`) и шаги/выстрелы/двери. Греп `NoiseSource::` по `src/`
   даёт **0 издателей** `Decoy` — только имя в таблице.
3. **Канистры не предметы.** `acid_canister`/`fuel_canister` — только пропы
   (`props.csv:40-43`); в `items.csv` строк нет, в руке не удерживаются, бросать
   нечего. `filter_canister` (`items.csv:137`) — MISC-деталь фильтра, не ёмкость.

## Таблица порогов энергии (ref_j) для сценария

| Звук/событие | ref_j | Порог скорости |
|---|---|---|
| `can_clatter` (банка 0.4 кг, `sound_table.h:168`) | 5.0 Дж | v = √(2·5/0.4) ≈ **5.0 м/с** (в комментарии таблицы: 0.35 кг при 5.3 м/с) |
| Пробой оболочки (`impact.cpp:122`) | `kImpactHpPerJoule`·½·ρ·V·v² против `material_hardness` | счита­ется по материалу стенки на месте |

## Воспроизведение (как только части соединятся)

На `#6 khrushi`: консолью выдать `noise_can`, бросить в бетон → ждём `decoy`-шум в
`[noise]`-тропе и реакцию моба-преследователя; выдать/бросить `fuel_canister` в
стенку → ждём пролив `fuel` (`pour_matter`, счётчик `uCnt` атомов) и звук по
`kMaterialImpact[tin]`. Сегодня первый шаг невозможен: предмет не бросается (п.1).

## Замер

- Издателей `NoiseSource::Decoy` в `src/`: **0** (греп, `856e88a`).
- Строк броска в `weapons_ranged.csv` с `proj_type=grenade`: **1** (`grenade`,
  строка 31); для `noise_can`: **0**.
- Строк `noise_can/acid_canister/fuel_canister` в `items.csv`: `noise_can` — 1
  (`:253`), канистры — **0**.

## Проверка по закону базиса (S34)

Все слова есть: `NoiseSource::Decoy` (ядро), строка `can_clatter` (таблица звуков),
`pour_matter` (закон пролива), `shell_breaks_on_impact` (закон пробоя). Механика
ложится **без правки ядра**: (а) ranged-строка `noise_can` в `weapons_ranged.csv`
с `thrownPropId=food_can`+фьюзом-нуллём и снятием explosive-фильтра для
не-боевых бросков (`combat.cpp:1559` — правка `giga_game`, не `core`); (б)
издатель `Decoy` в `impact_sound` по строке-носителю (`impact.cpp:90`); (в)
предметные строки канистр в `items.csv`. Это строки таблиц, правки ядра не требуют —
RFC-вопрос лишь в слове «тихий бросок не-взрывчатого» (снять фильтр или завести
`proj_type=lob` — решает владелец).
