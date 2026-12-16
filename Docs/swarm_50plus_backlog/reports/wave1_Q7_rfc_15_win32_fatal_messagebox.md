# RFC 15 · GH2-0990 · Тихие фатальные выходы `main.cpp` при `/SUBSYSTEM:WINDOWS`

**Слот:** Q7 (core-rfc-b), волна 1 · **Режим:** READ-ONLY, правок не вносилось · **Дата:** 2026-12-16
**Адресат:** хозяин `src/app/main.cpp` (линия А/Б)

## Суть

Сборка релиза включается `GIGA_WIN32_SUBSYSTEM` (по умолчанию **ON** при
`GIGA_RELEASE_PACKAGE=ON`, `cmake/GigaPackaging.cmake:18-19,71-76`): цель получает
`WIN32_EXECUTABLE TRUE` + `/ENTRY:mainCRTStartup`. В этом режиме у процесса нет консоли,
и весь диагностирующий вывод через `std::fprintf(stderr, ...)` не виден пользователю.

При этом `SDL_ShowSimpleMessageBox` **не вызывается ни разу** во всём дереве
(`grep -rn "SDL_ShowSimpleMessageBox" src/` — 0 совпадений, проверено на `856e88a`).
Любой фатальный отказ ранней инициализации завершает процесс молча: окно не создано,
сообщения нет, в журнале — только `crash_log` (не адресован пользователю).

## Полный список тихих вылетов (все `return 1` из `main`, `856e88a`)

| # | `main.cpp:строка` | Что падает | Вывод перед выходом |
|---|---|---|---|
| 1 | `src/app/main.cpp:357` | `SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMEPAD)` | stderr: `SDL_Init: …` |
| 2 | `src/app/main.cpp:371` | `SDL_CreateWindow` | stderr: `SDL_CreateWindow: …` |
| 3 | `src/app/main.cpp:392` | `gpu::VulkanDevice::init` — нет Vulkan/драйвера | stderr: `Vulkan device init failed` |
| 4 | `src/app/main.cpp:404` | `gpu::VulkanRenderer::init` — свапчейн/SPIR-V | stderr: `Renderer init failed` |
| 5 | `src/app/main.cpp:423` | `gpu::VoxelMirror::init` | stderr: `Voxel mirror init failed` |
| 6 | `src/app/main.cpp:445` | `gpu::MaterialTextures::init` (куб-проход) | stderr: `Cube pass init failed` |
| 7 | `src/app/main.cpp:460` | `gpu::RaymarchPass::init` | stderr: `Raymarch pass init failed` |
| 8 | `src/app/main.cpp:479` | `gpu::PropPass::init` (пропы+тела) | stderr: `Mesh pass (props + bodies) init failed` |
| 9 | `src/app/main.cpp:520` | `gpu::ImGuiLayer::init` | stderr: `ImGui init failed` |
| 10 | `src/app/main.cpp:846` | `population seeding failed to embody a player` | stderr |

Все 10 — до/без пользовательского UI: сообщения уходят в stderr, который при
`/SUBSYSTEM:WINDOWS` некуда читать. `--prof`-перенаправление stderr в файл
(`src/app/app_cli.cpp:144-146`) работает только если пользователь сам передал `--prof`.

## Существующее смягчение и его предел

`crash_log_install` ставится рано (`src/app/main.cpp` ~340, до `SDL_Init`) — но он
пишет `crash.log` при падении/крэше, а не при штатном `return 1`. Пункты 1–10 —
штатные выходы, `crash.log` пуст, Steam показывает «процесс завершился» без причины.

## Воспроизведение

Windows, релизный пакет (`-DGIGA_RELEASE_PACKAGE=ON`, `GIGA_WIN32_SUBSYSTEM=ON`):
переименовать/заблокировать драйвер Vulkan или подменить `shaders/` так, чтобы
`renderer.init` вернул false → процесс молча умирает, ни окна, ни сообщения.
(Проверка статическая; GPU-воспроизведение — на машине владельца, см. «Среда» ниже.)

## Замер

- Совпадений `SDL_ShowSimpleMessageBox` в `src/`: **0** (`grep -rn`, `856e88a`).
- Фатальных ранних `return 1` до первого кадра: **10** (таблица выше).
- `GIGA_WIN32_SUBSYSTEM` default: **ON** при `GIGA_RELEASE_PACKAGE=ON`
  (`cmake/GigaPackaging.cmake:18-19`).

## Рекомендация

После `SDL_Init` (пункт 1 — сам `SDL_Init` ещё без окна, но `SDL_ShowSimpleMessageBox`
работает и без окна) и на всех 9 последующих выходах — `SDL_ShowSimpleMessageBox`
с текстом из того же `SDL_GetError()`/строки; для пункта 1 (отказ самого `SDL_Init`)
— `MessageBoxW` из WinAPI или запись в `crash.log` с человекочитаемой причиной.
Файлы класса `shell`/`main.cpp` — за линией А/Б, правка только у хозяина.

## Среда замера

Замер статический (Linux-среда слота, GPU/Windows-машина недоступны — см. отчёт
`wave1_Q7.md`, §«Ограничения среды»). Список строк полон: получен грепом всех
`return <int>` в `main` (`grep -n "return [1-9]"`) с разбором каждого контекста.
