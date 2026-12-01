// НАВЕС СВЕТА — проп или носитель, который светит (ступень навесов L5, CANON S32/S33, П4а).
//
// Строка параметров света живёт в data/lights.csv ([game/light_table.h]); проп сам по
// себе ([prop_system.h]) остаётся чистой моделью и не хранит ни радиуса, ни мерцания, ни
// программы щитка. Вешает свет этот модуль (`attach_prop_light`), вызываемый сеялками
// (`floor_dress`), модулями этажа (через `floor_window.h`) и восстановлением сейва.
#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/watch.h"       // watch_light_phase — фаза цикла для программы щитка (S15.4)
#include "ecs/registry.h"
#include "game/light_table.h" // LightId, kNoLightId
#include "game/prop_system.h" // PropMeshInstance
#include "world/level_stack.h"

namespace giga::game {

struct FloorRooms;

// «Не в статик-таблице света»: проп, рождённый после постройки таблицы этажа,
// или сорванный в RagdollRoll — светит динамическим хвостом. Значение обязано
// совпадать с gpu::kNoLightSlot (game не видит render — static_assert на шве
// в app/main.cpp).
inline constexpr std::uint32_t kNoLightSlot = 0xFFFFFFFFu;

// Навес света на сущности — POD-копия строки data/lights.csv (или ручных
// параметров в тестах) при спавне. Коллектор света ([main.cpp] collect_scene_lights)
// видит любую сущность с этим компонентом — спец-случаев «лампочка» в коде нет
// ([ddalight.md]). Mains-профиль гаснет от power cut и фаз щитка; прибор со своим
// питанием (crt/none) — нет. dropM — подвес: свет у нижней кромки арматуры
// (полвысоты меша), а не внутри неё.
struct PropLight {
    vec3  color{1.0f, 1.0f, 1.0f};
    float radiusM   = 0.0f;
    float intensity = 0.0f;
    float dropM     = 0.0f;
    // Слот в статик-таблице света этажа (= id для бейка видимости
    // light_vis_bake); назначается при постройке таблицы в app.
    std::uint32_t slot = kNoLightSlot;
    std::uint8_t coneDeg = 0; // полуугол, 0 = омни
    std::uint8_t flicker = 0; // FlickerProfile ordinal
    // Кэш программы СВОЕГО щитка (ближайшего по тору; источник —
    // ShieldProgram, единственный писатель кэша — assign_lamp_shields).
    // Применяется только к mains — прибор со своим питанием фаз не знает,
    // ровно как power cut. Дефолт круглосуточный: этаж без щитков светит
    // как светил.
    std::uint8_t phaseLevels[4] = {100, 100, 100, 100};
    std::uint8_t phaseOffset = 0; // сдвиг в фазах 0..3
    // Какой строкой data/lights.csv навешен свет (kNoLightId = ручной/без строки).
    // Персистится в PropRecord (floor v10), чтобы при восстановлении сейва навес
    // возрождался тем же светом.
    std::uint16_t lightId = kNoLightId;
};

// ПРОГРАММА ЩИТКА (S15.4, посажена 2026-09-05): фаза цикла — параметр
// щитка; время ламп не трогает (S15.3 «часы ничего не толкают»). Уровни —
// проценты по четырём фазам watch_light_phase ([core/watch.h], сдвиг 17 =
// две вахты). Дефолт — круглосуточный полный: движок политики не навязывает
// (S10); фазы включаются ДАННЫМИ модуля — stamp_shield_programs выводит
// программу из declared-глаголов комнаты щитка. Перештамповка на КАЖДОМ прибытии
// (generate И restore) — закон масок S18: декларация — чистая функция
// модульных данных, в сейв не едет.
struct ShieldProgram {
    std::uint8_t levels[4]   = {100, 100, 100, 100}; // % по фазам цикла
    std::uint8_t phaseOffset = 0;                    // сдвиг в фазах 0..3
};

// Уровень фазы на данном тике — ЧИСТАЯ функция (headless-тестируема).
inline float shield_phase_level(const std::uint8_t levels[4],
                                std::uint8_t phaseOffset,
                                std::uint64_t tick) {
    const int ph = (watch_light_phase(tick) + phaseOffset) & (kLightPhases - 1);
    return static_cast<float>(levels[ph]) * 0.01f;
}

// ПЕРЕПИСЬ СВЕТА ЭТАЖА — прибор, печатается на каждом прибытии рядом с
// `[light-bake]` (строка `[свет]`). Отпечаток не зависит от порядка обхода
// (сумма хешей навесов): тот же мир с теми же навесами даёт то же число
// бит-в-бит, как бы ни лёг пул компонентов. В отпечаток входят числа, которые
// навес ПОЛУЧАЕТ из строки (цвет, радиус, интенсивность, подвес, конус,
// мерцание), позиция носителя и биты мерцания поверхности; фазы щитка — нет
// (их пишет программа щитка после). Им судился перенос света из props.csv в
// lights.csv (П4а): эталон до переноса — этажи 4/5/6 `7c18d74c1c086295` /
// `54d54a93f32f45e3` / `b7e7331a2b64ca6a`.
struct LightCensus {
    std::uint32_t lights = 0; // навесов света на слое
    std::uint32_t mains = 0;  // из них на общей сети (гаснут от щитка)
    std::uint64_t print = 0;  // отпечаток
};
LightCensus light_census(const Registry& reg, LayerId layer);

// Навесить свет строки data/lights.csv на уже рождённую сущность.
// Ставит PropLight (цвета, радиус, интенсивность, конус, профиль мерцания,
// dropM = полвысоты PropMesh если он есть) и синхронизирует профиль мерцания
// в биты 0..2 PropMesh::flags → prop.frag. Безопасный no-op и возврат entt::null
// при невалидной сущности или kNoLight.
Entity attach_prop_light(Registry& reg, Entity prop, LightId id);

// Перештамповать программы всех щитков слоя из declared-глаголов их комнат:
// комната, где модуль объявил «спать» (declared[kVerbSleep] > 0), живёт
// жилым ритмом полный→рабочий→дежурный→тьма {100,60,25,0}; щиток вне таких зон —
// круглосуточный. Возвращает число щитков. Зовётся на каждом прибытии ПОСЛЕ rooms_declare.
std::uint32_t stamp_shield_programs(Registry& reg, const FloorRooms* rooms,
                                    LayerId layer);

// Привязать каждую mains-лампу слоя к ближайшему щитку (тороидально) и
// скопировать его программу в кэш PropLight. Лампа без щитков на этаже
// остаётся круглосуточной. Возвращает число привязанных ламп.
std::uint32_t assign_lamp_shields(Registry& reg, LayerId layer);

// Collect StaticPropTag + PropMesh + Transform (+ optional Renderable) into a
// flat instance list for PropPass upload. Detached DynamicBodyTag props are
// excluded (the body collector owns them). [jirnyak.md] §18 PropPass passive skin.
// tick — для фазы щитка: плафон mains-лампы гаснет вместе со светом
// (S15.4 шаг 4, «свет И emissive синхронно»). Пересборка редкая — граница
// фазы раз в 17.5 мин поднимает propPassNeedsRebuild в app.
std::uint32_t collect_static_prop_mesh_instances(const Registry& reg, LayerId layer,
                                                 std::uint64_t tick,
                                                 std::vector<PropMeshInstance>& out);

} // namespace giga::game
