// ОБЩИЕ СЕЯЛКИ ПОСТАНОВКИ — политика расстановки по полосам строки модуля
// (класс M, сборщик; CANON S33). Настенные устройства, напольные станции,
// потолочные лампы: ЧТО и С КАКОЙ плотностью — полосы `FloorSpec` модуля, здесь
// механика кандидатов. Жили в `prop_system.cpp` (ступень пропов L4) до
// 2026-12-01: сеялка ставит ПАРУ «проп + навесы» (items-as-props П4), а навес
// выше пропа по лестнице — значит, ставить пары вправе только сборщик.
// Примитивы постановки и фрейм (`place_prop_*`, `seed_step`, `seed_faces`) —
// [prop_system.h].
#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/floor_spec.h"     // DeviceBand — полосы строки модуля
#include "world/level_stack.h"   // LayerId

namespace giga {
class World;
}

namespace giga::game {

// Seed wall-mounted devices by scanning MacroGrid with the deterministic
// spatial_hash wall rules (kSaltWall branch in the .cpp). АГНОСТИЧНЫЙ
// ПРИМИТИВ: ЧТО ставить и С КАКОЙ плотностью — полосы `bands` из строки
// этажа ([game/floor_spec.h] FloorSpec::wallDevices, решение владельца
// 2026-11-07 «политика расстановки в общем коде — дефект»); здесь только
// механика (кандидат у стены, заподлицо по surface, якорь в клетку стены).
// Полоса с per2000 == 0 пропускается. Returns count successfully spawned.
// «СТЕНА» — СЛОВО ФРЕЙМА: сосед по оси КАСАТЕЛЬНОЙ ПЛОСКОСТИ гравитации
// `world.gravity()`, а не фиксированно x/y (до 2026-11-08 шапка обещала
// изотропию, которой в теле не было). Режим Zero объявляет все шесть граней —
// по образцу bake_antourage; жребий при этом остаётся ОДИН на клетку, так что
// заказанная строкой этажа плотность не умножается на число фреймов.
// [jirnyak.md] §18 — sim must not read propPass.get_terminal_positions().
std::uint32_t seed_wall_interactables(Registry& reg, const World& world,
                                      LayerId layer, std::uint32_t seed,
                                      const DeviceBand* bands,
                                      std::size_t bandCount);

// НАПОЛЬНЫЕ СТАНЦИИ (владелец 2026-11-07: «станки в мир»): тот же агностичный
// примитив, что сеялка стен, но устройство СТОИТ НА ПОЛУ спиной к стене —
// опора снизу обязательна, позиция прижата к реальной поверхности стены
// (slide, как у панелей), якорь — в ПОЛ (вырезали пол — станок падает).
// Полосы — FloorSpec::floorDevices строки этажа; соль своя (kSaltFloorDevice),
// чтобы станок не коррелировал с панелью той же клетки. Returns count spawned.
// «ПОЛ» — СЛОВО ФРЕЙМА: грань, ПРОТИВОПОЛОЖНАЯ направлению гравитации в этой
// точке (`world.gravity()`), а не `z - 1`; «стена за спиной» — касательная
// плоскость ЭТОЙ опоры. Режим Zero объявляет все шесть граней (образец —
// bake_antourage): станок встаёт на ту, что первой окажется твёрдой, одним
// проходом и одним жребием на клетку.
std::uint32_t seed_floor_standing_devices(Registry& reg, const World& world,
                                          LayerId layer, std::uint32_t seed,
                                          const DeviceBand* bands,
                                          std::size_t bandCount);

// Seed ceiling lamps from MacroGrid ceiling rules (kSaltLight, твёрдая грань
// «вверх», одна лампа на блок pitch×pitch). АГНОСТИЧНЫЙ ПРИМИТИВ, как сеялки
// стен и пола: КАКОЙ плафон — полосы `mix` из строки этажа
// ([game/floor_spec.h] FloorSpec::ceilingLights). ВНИМАНИЕ: веса читаются как
// СМЕСЬ (знаменатель Σ весов), а не как плотность из 2000 — плотность здесь
// задаёт решётка блоков, выведенная из досягаемости плафона. Пустая смесь
// (nullptr / все нули) = ни одной лампы. Шаг решётки и headroom по-прежнему
// выведены из строки света bare_bulb как ЭТАЛОННОЙ фикстуры (не из полос: у
// FloodLamp радиус вдвое больше, pitch стал бы 16 вместо 8 и ламп стало бы
// вчетверо меньше).
// «ПОТОЛОК» — СЛОВО ФРЕЙМА: грань ПО направлению «вверх» гравитации
// `world.gravity()`, а не `z + 1`. Решётка блоков тоже фреймовая — pitch по
// касательным осям, один слой по вертикальной; при Zero касательны все три,
// и решётка становится изотропной pitch³ («этажей» в невесомости нет). Это и
// есть деление бюджета на число фреймов, которого требует [world/gravity.h].
// Лампа — СЦЕНОГРАФИЯ, не интерактив (чистка 2026-11-07: висячий промпт
// «LIGHT BULB» снят — ветки исполнения E не было никогда): свет и HUD читают
// PropLight/PropOf сущностей, выстрел — PropFallMode строки; propPass
// по-прежнему render-only. [jirnyak.md] §18 Sim→Render invariant.
std::uint32_t seed_ceiling_lights(Registry& reg, const World& world,
                                  LayerId layer, std::uint32_t seed,
                                  const DeviceBand* mix, std::size_t mixCount);

} // namespace giga::game
