# Отчёт NEON-93: прямые PCM-транзиенты, привязка к телу и читатель GH2VPK1 (2026-12-20)

Дата проверки: 2026-12-20. Стенд: Windows MSVC 19.44 (`/std:c++latest /MD /O2 /W4 /WX /permissive-`).

## 1. Изменённые и добавленные файлы

1. [sound_cue.cpp](file:///C:/gigahrush2/src/game/sound_cue.cpp#L14-L74): в `sound_cue_step` добавлено обновление координат `(n.x, n.y, n.z)` живых записей `NoiseField` для звуков, привязанных к движущемуся телу (`is_carried_cue`), по `reg.try_get<const Transform>(e)` каждый тик (`125 Гц`).
2. [audio_types.h](file:///C:/gigahrush2/src/audio/audio_types.h#L15-L120): добавлены константы пула речи (`kMaxVoiceBuffers = 4`, `kMaxVoiceSamples = 480000`), предикат `sound_follows_actor`, поля `AcousticEval` (`directMix`, `directGain`, `voiceCutoffHz`) и поля `SpatialVoice` (`actor`, `clipFrames`, `pcmFirst`, `pcmSamples`, `pcmCursor`, `directMixCur`, `directGainPrevL/R`, `voiceLpZ`, `voiceBuf`, `followActor`, `isVoice`, `directInit`).
3. [audio_mixer.h](file:///C:/gigahrush2/src/audio/audio_mixer.h#L21-L109) и [audio_mixer.cpp](file:///C:/gigahrush2/src/audio/audio_mixer.cpp#L10-L535): хранение компактного моно `int16_t` дубля (`pcmBank_`) рядом с базисом, плавный 12 мс кроссфейд `dry PCM <-> 16 полос` с линейной интерполяцией усиления на каждом сэмпле, субхоповая точность `delaySamples` (до 1 сэмпла), нулевой расход бюджета 32 синусов для прямых PCM-голосов и фиксированный пул из 4 буферов речи (`3.84 МиБ`, выделяется один раз в конструкторе, `0` аллокаций в `mix_frames`).
4. [vpk_voice.h](file:///C:/gigahrush2/src/audio/vpk_voice.h#L1-L111) и [vpk_voice.cpp](file:///C:/gigahrush2/src/audio/vpk_voice.cpp#L1-L407): бинарный читатель формата `GH2VPK1` (проверка заголовка `32 Б` и `CRC32`, сортированный индекс `24 Б`, сопутствующий `by_text_hash` из `.vpk.json`, `FNV-1a64` по `unsigned char`, порядок слоёв `V5 > V3 > V2 > V1`, динамическая загрузка `libopus` через `SDL_LoadObject` без сетевых зависимостей, 16-слотовый LRU-кэш на главном потоке, `0` I/O и аллокаций в аудиопотоке, тихий отказ при отсутствии `.vpk` или `libopus`).
5. [audio_system.h](file:///C:/gigahrush2/src/audio/audio_system.h#L1-L97) и [audio_system.cpp](file:///C:/gigahrush2/src/audio/audio_system.cpp#L1-L450): привязка позиции активных голосов к телу-излучателю (`resolve_actor_pos` через `const Transform` и `const AABB`, `body_eye` для речи, уровень рук/груди для оружия и перезарядки), расчёт `directMix` (`1.0` до `6 м` без преград, плавный спад `6..12 м`, `0.0` за стеной/порталом), `voiceCutoffHz` по отношению полос `SoundField`, методы `play_speech` и `play_speech_key`.
6. [main.cpp](file:///C:/gigahrush2/src/app/main.cpp#L66-L67), [main.cpp](file:///C:/gigahrush2/src/app/main.cpp#L838-L843), [main.cpp](file:///C:/gigahrush2/src/app/main.cpp#L1700-L1724), [main.cpp](file:///C:/gigahrush2/src/app/main.cpp#L2076-L2107): пересадка слушателя с таза на `game::body_eye`, передача `&reg` и токена игрока в `audioSys.update`, разрешение каталога `data/voicepacks` и вызов `audioSys.play_speech` сразу после `speech_say`.
7. [CMakeLists.txt](file:///C:/gigahrush2/CMakeLists.txt#L616-L617): добавлен `src/audio/vpk_voice.cpp` в `GIGA_APP_SOURCES` (внутри `if(NOT GIGA_CORE_ONLY)`: `giga_audio` и `GIGA_CORE_ONLY=ON` не тянут SDL3 и не меняются).
8. Чистка лишних комментариев в [basis_transcode.h](file:///C:/gigahrush2/src/audio/basis_transcode.h), [basis_transcode.cpp](file:///C:/gigahrush2/src/audio/basis_transcode.cpp), [dsp_math.h](file:///C:/gigahrush2/src/audio/dsp_math.h), [spatial_audio.h](file:///C:/gigahrush2/src/audio/spatial_audio.h), [spatial_audio.cpp](file:///C:/gigahrush2/src/audio/spatial_audio.cpp).

## 2. Точный C++ API для стыковки речи (для NEON-95 и L1)

Заголовок: `src/audio/audio_system.h` (и `src/audio/vpk_voice.h`).

```cpp
std::uint64_t giga::audio::vpk_fnv1a64(const char* utf8Text) noexcept;

bool AudioSystem::play_speech(const char* utf8Text, const vec3& srcPos, float levelDb,
                              std::uint32_t actor, float pitchScale, const MacroGrid& grid,
                              const game::SoundField* soundField = nullptr,
                              const SubField<CellType>* subMat = nullptr,
                              float gain = 1.0f);

bool AudioSystem::play_speech_key(std::uint64_t clipKey, const vec3& srcPos, float levelDb,
                                  std::uint32_t actor, float pitchScale, const MacroGrid& grid,
                                  const game::SoundField* soundField = nullptr,
                                  const SubField<CellType>* subMat = nullptr,
                                  float gain = 1.0f);
```

Порядок поиска паков в `VpkVoiceBank::mount_auto`:
1. `GIGA_VOICEPACK_DIR`
2. Явный `voiceDir` (`resolve_resource_dir`)
3. `<exe>/data/voicepacks`, `<exe>/voicepacks`, `data/voicepacks`, `voicepacks`

Приоритет слоёв: `voice_reactive_v5_<lang>.vpk` > `voice_unique_v3_<lang>.vpk` > `voice_<lang>_v2.vpk` > `voice_<lang>.vpk`.
Для декодирования сырых пакетов `[u16 len][Opus payload]` используется `libopus` через `GIGA_OPUS_LIB`, каталог рядом с exe, каталог `voicepacks` или системные пути ОС (`opus.dll` / `libopus.dylib` / `libopus.so.0`).

## 3. Замеры и доказательства

1. **Компиляция MSVC `/std:c++latest /MD /O2 /W4 /WX /permissive-`:**
   - `audio_mixer.cpp`, `basis_transcode.cpp`, `spatial_audio.cpp`, `vpk_voice.cpp`, `audio_system.cpp`, `sound_cue.cpp`: `0` ошибок, `0` предупреждений.
   - `src/app/main.cpp` (`/Zs`): `0` ошибок, `0` предупреждений.
2. **Живой прогон бинарного стенда (`%TEMP%\neon93_verify\verify.exe`) на реальных паках `data/voicepacks/` и `data/sounds/weapons/bolt_ak_01.wav`:**
   - Отсутствующий каталог паков -> `0` падений, `ready=false`.
   - Монтирование RU-слоёв: `3` слоя (`voice_reactive_v5_ru.vpk`: `300`, `voice_unique_v3_ru.vpk`: `840`, `voice_ru_v2.vpk`: `7881`), итого `9021` запись и `9021` текстовый ключ, `CRC32` пройден, `libopus` загружен динамически.
   - Покрытие `data/speech_lines.csv`: **`6657 / 6657` (`100.0%`)** совпадений по `vpk_fnv1a64`.
   - Декод реальных клипов: V2 (`layer=2`, `voiceIdx=2`) -> `212 160` сэмплов (`4.42 с`); V5 (`row 6358`, `layer=0`) -> `221 760` сэмплов (`4.62 с`).
   - Кроссфейд `BoltAk` (`dry PCM -> 16 полос`): `dry_rms=0.0200`, `crossfade_wet_rms=0.0997`, максимальный скачок на границе переключения `boundary_max_step=0.0216` (щелчков нет), буфер PCM для `bolt_ak_01.wav` = `119.7 КБ`.
   - Микширование речи через `AudioMixer::play_voice_pcm`: `rms=0.1506`, `active=2`, `0` аллокаций в `mix_frames`.
3. **Структурные гейты:**
   - `source_rules`: `GIGA_SOURCE_RULES=PASS files_scanned=515`, `GIGA_COMMENTS lines=1637/1694 tails=1602/1634` (`-7` строк и `-8` хвостов).
   - `core_lock`: `GIGA_CORE_LOCK=PASS files=1919 locked=17 writers=0`.
   - `ladder`: `GIGA_LADDER=PASS files=501 modules=234 wall=0 up=0 cycle=6 hcycle=0 scycle=0 writers=168/169` (`-1` писатель).
   - `ladder_acyclic`: `GIGA_LADDER_ACYCLIC=PASS rungs=15 edges=21`.
   - `wired`: `GIGA_WIRED=PASS entry_points=52 deferred=0 stale_rows=0`.
   - `code_map.py --numbers`: `writers=168` (было `169`).

## 4. Проверка в игре

Собери полную сборку, положи `opus.dll` рядом с `gigahrush2.exe` (или задай `GIGA_OPUS_LIB`), запусти игру с `--sound`: перезарядка АК/ПМ на бегу щёлкает металлом у рук без отзвука за спиной, при уходе за бетонную стену плавно глушится базисом, а ближайший житель говорит озвученной репликой с отслеживанием позиции головы.
