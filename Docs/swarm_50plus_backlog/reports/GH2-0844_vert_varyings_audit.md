# GH2-0844 — аудит выходных varyings всех 7 вершинных шейдеров

Слот ui-misc, ветка `swarm/ui-misc`, база `origin/main` 2026-12-16.
Скоуп тикета — только `.vert`; `.frag`-пары в эту волну принадлежат
другим слотам (GH2-0826..0829 post_pass, 0833/0835 raymarch, 0838/0839
prop, 0841 cloth+wire, 0842 particle, 0843 shard), поэтому интерфейс
vert↔frag в этом тикете не менялся — правка .vert без .frag роняет
валидацию интерфейсов (DoD требует 0 ошибок). Итог: полный аудит +
план упаковки как RFC владельцам .frag-слотов.

## Замер: карта выходов и потребление

Проверено чтением пар vert+frag: **каждый выход каждого шейдера
потребляется своим .frag** — мёртвых varyings нет, сносить нечего.

| Шейдер | Выходы (location) | Пропускная способность | Потребление |
|---|---|---|---|
| prop.vert | 12: vObjNormal(0) vColor(1) vWorldPos(2) vAo(3,float) vMat(4,flat) vLightSlot(5,flat) vFlags(6,flat) vObjPos(7) vUv(8) vSeed(9,flat) vLook(10,flat) vRot(11,flat,vec4) | 12 локаций/вершину, ~148 байт | все 12 в prop.frag:4-15 |
| cloth.vert | 3: vWorldPos(1) vNormal(2) vColor(3,flat) | ~40 байт | все в cloth.frag:13-15 |
| particle.vert | 4: vColor(0) vMisc(1) vUv(2) vWorldPos(3) | ~40 байт | все в particle.frag:13-16 |
| shard.vert | 2: vWorldPos(1) vColor(2) | ~28 байт | все в shard.frag:13-14 |
| wire.vert | 2: vWorldPos(1) vColor(2) | ~28 байт | все в wire.frag:13-14 |
| raymarch.vert | 1: vNdc(0) | 8 байт | raymarch.frag:4 |
| post_pass.vert | 2: vNdc(0) vUv(1) | 16 байт | post_pass.frag:3-4 |

## Где реальный выигрыш (RFC владельцам .frag-слотов)

TBDR (M2 Pro) платит за каждую локацию интерполяции; prop.vert —
самый дорогой путь (каждый проп-вершине тащит 12 локаций).

1. `shaders/prop.vert:40-51` + `shaders/prop.frag:4-15` — 12 → 9 локаций:
   - `vAo` (float, одна локация) упаковать в `vColor.a`: оба меняются
     пер-вершинно/пер-инстансово, интерполяция общая. Экономия 1 локация.
   - 5 flat uint (`vMat`, `vLightSlot`, `vFlags`, `vSeed`, `vLook`) —
     по uvec4: локация 4 = uvec4(vMat, vLightSlot, vFlags, vSeed),
     локация 5 = uvec4(vLook, -,-,-). Экономия 2 локации (5 → 2).
   - Итого 12 → 9, −25 % трафика на проп-вершину (~148 → ~112 байт).
   - Дальше только с ломкой семантики: vObjNormal+vObjPos → vec4
     (нормаль в xyz, длина/ao-остаток в w) — можно ещё −1, но усложняет
     декод нормали в prop.frag:решение за слотом GH2-0838/0839.
2. `shaders/post_pass.vert:3-4` + `shaders/post_pass.frag:3-4` —
   vNdc+vUv → один vec4 (xy=Ndc, zw=Uv): −1 локация на fullscreen-треугольник.
   Чисто косметика (3 вершины), делать только вместе с п.1 одним коммитом
   к слоту пост-процесса.
3. cloth/particle/shard/wire/raymarch — уже плотные (2-4 локации,
   дублирования нет), трогать нечего: перепаковка vec3+float в vec4
   везде потребовала бы ломать flat-квалификаторы, а значит и семантику
   интерполяции — выигрыш байт нулевой.

## Замечание по входам

`shaders/prop.vert:3-13`: входной location 8 пропущен (4→5, 7→9) —
разметка per-instance атрибутов живёт в C++ (пайплайн prop_pass), к
трафику varyings отношения не имеет, но при следующем касании
пайплайна стоит ужать: два uint-атрибута упакуются одним локейшеном
usvec4/uchar-атрибутами. Вне скоупа этого тикета (prop_pass.cpp).

## Верификация

- glslc/spirv-val в Linux-песочнице отсутствует (нет Vulkan SDK) —
  компиляция 7 .vert BLOCKED(hw). Шейдеры в этой ветке не менялись,
  поэтому деградации нет; прогнать `glslc -O --target-env=vulkan1.0` +
  `spirv-val` на интеграторе после вливания RFC (пункты 1-2 требуют
  синхронной правки .frag).
- Аудит потребления выполнен чтением всех 7 пар исходников на этой
  базе; числа байт — по правилам std430 flat/интерполяции.
