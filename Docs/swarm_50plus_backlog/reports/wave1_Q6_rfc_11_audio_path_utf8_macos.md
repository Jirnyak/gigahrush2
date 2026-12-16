# RFC 11 (GH2-0986): `resolve_sound_dir()` — ANSI `getenv` ломает кириллические пути Windows, а `../Resources/data/sounds` macOS-бандла в кандидатах нет

- **Тикет:** GH2-0986 (T2-MED, READ-ONLY)
- **Слот:** Q6, волна 1
- **Статус:** RFC оформлен, ядро и оболочка не правились (READ-ONLY)
- **HEAD на момент замера:** `aaf3f1c` (после RFC 10)

## 1. Тезис

Резолвер каталога звуков — единственный в дереве, кто (1) читает переменную окружения ANSI-`std::getenv`, а не UTF-16-каналом Windows, и (2) не пробует каталог `Resources` macOS-бандла. Оба приёма в проекте уже имеют правильный эталон — `resolve_resource_dir` (`src/app/app_paths.cpp:402-437`) и `resolve_texture_dir` (`src/render/material_textures.cpp:104-130`); звук отстаёт от обоих.

## 2. Доказательство [файл:строка]

| Факт | Место |
|---|---|
| Дефект А (Windows): `std::getenv("GIGA_SOUND_DIR")` — ANSI-канал (ACP/CP1251 у кириллического хоста); на Windows значение кириллического пути приходит в однобайтовой кодировке и идёт в `is_dir()` как «UTF-8» | `src/audio/audio_system.cpp:73-74` |
| `is_dir` трактует вход как UTF-8: `std::u8string(utf8.begin(), utf8.end())` | `src/audio/audio_system.cpp:67-72` |
| Эталон: env читается UTF-16 → UTF-8 (`GetEnvironmentVariableW` + `wide_to_utf8`) | `src/app/app_paths.cpp:76-91` (`get_env_utf8` / `get_env_by_name_utf8`) |
| Эталон-потребитель env: `resolve_resource_dir` берёт `get_env_by_name_utf8(envVar)` | `src/app/app_paths.cpp:405-408` |
| Дефект Б (macOS): кандидаты звука — только `data/sounds`, `../data/sounds` (от base) и `data/sounds`, `../data/sounds`, `../../data/sounds` (от cwd); **`../Resources/data/sounds` отсутствует** | `src/audio/audio_system.cpp:75-84` |
| Эталон: текстуры пробуют `../Resources/data/textures` | `src/render/material_textures.cpp:108-119` |
| Эталон: `resolve_resource_dir` пробует `join_path(base, "../Resources")` | `src/app/app_paths.cpp:410-418` |

Сценарий воспроизведения:
- **Windows-хост с кириллическим путём** (пользователь «Тгач SITE» в `C:\Пользователи\…`, `GIGA_SOUND_DIR` задан): ANSI-`getenv` отдаёт байты CP1251, `is_dir` строит из них «UTF-8»-путь — каталог не находится, звуки немы; текстуры тем же сценарием находятся (эталонный канал).
- **macOS bundle**: `AudioSystem::init()` грузит из `resolve_sound_dir()` — в бандле ни один из пяти кандидатов не существует (`Contents/MacOS/data/sounds` не packaging) — игра беззвучна; текстуры того же бандла находятся.

## 3. Замер

- Кандидатов у звука: 2 (base) + 3 (cwd) = **5**, из них со словом `Resources`: **0**.
- Кандидатов у текстур: 4 (base) + 4 (cwd) = **8**, со словом `Resources`: **1** — `material_textures.cpp:112`.
- ANSI-`getenv` в резолверах ресурсов: **1 из 3** (`audio_system.cpp:73`; `app_paths.cpp:405` и `material_textures.cpp:104` — UTF-8-канал).
- Пробного файла у звука нет (`probeFile` отсутствует — каталог принимается без проверки содержимого, в отличие от `resource_dir_ok(..., probeFile)`, `app_paths.cpp:407`): молчаливый неверный каталог принимается раньше правильного.

## 4. Предложение (минимальный путь)

Заменить тело `resolve_sound_dir()` на вызов `resolve_resource_dir("GIGA_SOUND_DIR", "data/sounds", SDL_GetBasePath(), <имя пробного wav из `sounds.csv`>, "")` — обе правки одного шва: env через UTF-16-канал и кандидат `../Resources/data/sounds` наследуются от эталона (`app_paths.cpp:402-437`) бесплатно. Пробный файл добавляет каталогу защиту от «пустого, но существующего» ответа. Точка одна — `src/audio/audio_system.cpp:73-85`; потребители (`load_sound_files`, `src/audio/`) не меняются.

## 5. Доказательство по закону базиса (S34)

Резолвер каталога ресурсов — существующая образующая оболочки (дверь `resolve_resource_dir`), звук обязан ей пользоваться, а не держать собственную уменьшенную копию: две системы, делающие похожее, — брак (закон базиса). Данных и слов ядра не требует вовсе — это чистка оболочки. Сценарий «немой бандл» не выражается данными — путь резолва не в таблицах; потому RFC.

## 6. Воспроизведение

```bash
sed -n '67,85p' src/audio/audio_system.cpp   # ANSI getenv + кандидаты без Resources
sed -n '402,437p' src/app/app_paths.cpp      # эталон: UTF-16 env + ../Resources
sed -n '104,130p' src/render/material_textures.cpp  # эталон: ../Resources/data/textures
```
Runtime-подтверждение на кириллическом Windows-хосте (недоступно в этой песочнице — нет Windows/Vulkan): задать `GIGA_SOUND_DIR=C:\Звуки` и сравнить логи `[audio]` звука и текстур.
