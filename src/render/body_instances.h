// body_instances.h — сборщик ДИНАМИЧЕСКОГО набора прохода пропов: тела.
//
// Шаг 2 «Одной системы мешей» ([markoaudit/plans/bodies.md], CANON S28.8):
// тела рисует тот же проход, что пропы ([render/prop_pass.h]) — тот же каталог
// мешей, тот же экземпляр, то же отсечение GpuCullPass полем зрения и туманом.
// Здесь живёт только СБОР: ECS → экземпляры, каждый кадр, со всеми правилами,
// которые нёс снесённый `BodyPass::upload` (шаг 2б, 2026-11-30):
//   * тело = Transform + AABB + Renderable на активном слое;
//   * носитель камеры не рисуется — заполнил бы вид от первого лица;
//   * StaticPropTag пропускается — статическую мебель рисует статический набор
//     ([jirnyak.md] §18); сорванный проп меняет его на DynamicBodyTag и падает сюда;
//   * тело с позой (`BodyParts`, пишет `body_parts_step`) рисуется ЧАСТЯМИ
//     своего плана, с ОДНИМ торическим образом на тело — сдвиг центра тела, иначе
//     части у шва разъехались бы по разным образам;
//   * иначе — бокс габарита, повёрнутый `RigidBody::q`; RigidBody без
//     ContactForm — СФЕРА (весь словарь форм солвера);
//   * тело дальше конца тумана (по центру, ближайший образ) не собирается —
//     статья kMaxBodies считает то, что внутри оболочки камеры.
// Рендер — чистая оболочка: сборщик читает только компоненты ядра и ничего не
// пишет в ECS.
#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "world/level_stack.h" // LayerId

namespace giga::gpu {

class PropPass;

// Очистить динамический набор `out` и собрать в него тела слоя `layer`
// вокруг камеры `camPos` (радиус тумана `fogEnd`). Возвращает число собранных
// ТЕЛ; экземпляров (частей) — `out.dynamic_count()`. Переполнение статьи кричит
// в PropPass::add_dynamic, сбор на нём останавливается.
std::uint32_t collect_body_instances(const Registry& reg, LayerId layer,
                                     const vec3& camPos, float fogEnd,
                                     PropPass& out);

} // namespace giga::gpu
