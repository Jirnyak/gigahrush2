# Камера — место, откуда рисуется кадр

Камера — рендер-система, а не сущность и не часть тела (решения 34 и 159). Она сидит на любом якоре:
теле, его сегменте, пропе, точке. Мир о ней не знает.

- **Код:** [src/sim/camera.h](src/sim/camera.h), [camera.cpp](src/sim/camera.cpp) — место и матрицы;
  [src/app/app_camera.cpp](src/app/app_camera.cpp) — где она сидит.

## Модель

- `CameraSeat` — состояние оболочки: якорь `to`, сегмент `node` (0 — сам якорь), кадр `local` в нём, `fovY`.
  Любой код оболочки вправе пересадить её, записав другое место; обратно её никто не возвращает.
- `camera_place` — место по умолчанию: ввод сменил тело — камера один раз села на его первый глаз. Тело
  умерло — она остаётся на той же части трупа.
- `compute_camera(reg, cam, aspect)` — глаз кадра в месте, вперёд `q·(1,0,0)`, вверх `q·(0,0,1)`; якорь
  исчез — `valid = false`, кадр держится прежний. Проекция `[0.05, kWorldExtent]`, ось Y перевёрнута для
  Vulkan. Наклон головы наклоняет и вид: камера читает кадр сегмента вместе с поворотом.
- Сегмент, на котором сидит камера, не рисуется; остальное тело видно, как у любого другого.
- Перекрестие рисуется, только пока камера сидит на глазу тела с вводом: прицел — центр конуса глаза
  (решение 200), и лишь оттуда он совпадает с серединой кадра.
- `camera_forward`, `camera_angles`, `camera_right`, `camera_basis` — углы в кадре гравитации, общие с вводом.
- `compute_stereo_camera` — стерео, объявлено владельцем легаси 2026-12-01: не чинить и не развивать.

## Clip-space note

**Resolved — do not "fix" this again.** `mat4_perspective` in
[core/math.h](src/core/math.h) emits **Vulkan `[0, 1]` depth**:
`m[10] = zf / (zn - zf)`, `m[14] = (zn * zf) / (zn - zf)`, so the near plane maps
to `z_ndc = 0` and the far plane to `1.0` — matching a depth buffer cleared to
`1.0` with `VK_COMPARE_OP_LESS`. The caller flips Y once (`proj.m[5] = -proj.m[5]`)
for Vulkan's +Y-down clip space, so world +Z renders up.

This paragraph used to say the projection "currently emits GL-style `[-1, 1]`
depth" and asked the next reader to convert it. That was stale, and the ask was
the dangerous half: converting an already-correct matrix inverts the depth test.

## Связи

Читает `Transform` и `BodyParts` ([ecs.md](history/ecs.md)); кадр идёт в [рендер](history/render.md) и в пузырь присутствия.
