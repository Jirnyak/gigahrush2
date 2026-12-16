# Чертёж интеграции голосовой шины `src/audio/` и локализации `CANON.md` S27.4 (`marko/core-voice-playback`)

> Статус на 2026-12-16: инженерная спецификация будущей ветки `marko/core-voice-playback` после закрытия шагов ЗВ5–ЗВ8 (`markoaudit/plans/core-closure.md:274-390`). Текущий коммит не меняет `src/audio/`, `src/game/`, `data/*.csv` и `CMakeLists.txt`, сохраняя заморозку `tools/core_boundary.txt`.

## Резюме и расчётные числа

Живая речь в ГигаХруще 2 сейчас выводится только текстом (`src/game/speech.cpp:204-229`, `src/game/conversation.cpp:114-168`), а мировой звук идёт через базис из 32 синусов и 16 полос шума (`src/audio/audio_types.h:16-19`). Сгонять человеческий голос в 32 синуса нельзя: базис смазывает согласные и даёт 7.7–7.9 дБ LSD на речи (`markoaudit/plans/core-closure.md:236-239`). Вместо этого ветка `marko/core-voice-playback` добавляет в `AudioMixer` 6 предвыделенных каналов `libopus` (48 кГц моно, без ресемплинга) с прогоном через существующую акустику стен `AcousticEval`, DSP противогаза и рупора Самосбора, а также единую дверь языка по `CANON.md` S27.4 с раздельным выбором языка текста и озвучки.

| Параметр контура | Проектное значение | Обоснование и опора в коде |
|---|---:|---|
| Голосовых каналов (`kMaxVoiceChannels`) | 6 (1 диалог + 1 PA + 4 толпы) | Не мешает 32 слотам мировых шумов (`src/audio/audio_types.h:13`) |
| Кодек и частота | `libopus` (BSD), 48 000 Гц моно, 28 кбит/с | Совпадает с `kAudioSampleRate = 48000.0f` (`audio_types.h:10`) |
| Аллокации и блокировки в `mix_frames` | 0 байт, 0 мьютексов, 0 I/O | Закон потока `SDLAudioP15` (`audio_system.cpp:20-22`, `185-194`) |
| Фиксированная RAM шины голосов | 230 КБ (без кучи в рантайме) | 6 декодеров (108 КБ) + 6 SPSC-колец (96 КБ) + PA-эхо (16 КБ) |
| CPU в аудио-колбэке (512 сэмплов) | <= 0.15 мс (из 10.67 мс окна) | 4-полосный EQ из `AcousticEval` + `SVF`/`fast_tanh` (`dsp_math.h`) |
| CPU фонового декодера `libopus` | <= 0.35 мс на 20 мс фрейм | Декодирование и `mmap` page-fault вынесены за пределы колбэка |
| Нарушения Лестницы S33 (`up` / `cycles` / `writers`) | `0` / `0` / `+0` | `speech`/`conversation` пишут факт в шину `B`, `audio` читает вниз |
| Размер `voice_ru.vpk` / `voice_en.vpk` | 37–65 МБ на язык | 3 476 реплик + PA, хранятся вне Git-объектов (LFS / Steam) |

Что утвердить перед стартом кодовой ветки `marko/core-voice-playback`:
1. Разрешение владельца на добавление `libopus` (BSD-3-Clause) в `_deps` CMake после закрытия ЗВ5–ЗВ8.
2. Выбор носителя факта речи на ступени `B`: новый `EventType::SpeechLine` в `src/game/event_bus.h:9-21` (вписывается в существующие 24 байта `Event`) или выделенный POD-буфер `SpeechQueue` рядом с `NoiseField`.
3. Добавление словаря `src/game/lang_table.h` (ступень `T` в `tools/ladder_rungs.txt`) как единой двери `CANON.md` S27.4.

---

## 1. Опорные точки в живом коде

Срез кодовой базы на 2026-12-16 фиксирует точные швы, к которым стыкуется голосовая шина без переписывания существующего звука.

| Подсистема | Файл и строки | Факт текущего состояния |
|---|---|---|
| Константы и голос микшера | `src/audio/audio_types.h:10-66` | 48 кГц стерео, блок 512 сэмплов, `kBasisHop = 256`, `kBasisBands = 16` (40–16000 Гц), `AcousticEval`, `SpatialVoice`, `AudioConfig` |
| Микшер и лимитер | `src/audio/audio_mixer.h:14-96`, `audio_mixer.cpp:195-409` | `render_hop()` собирает 32 синуса и 16 полос шума; `mix_frames()` панорамирует голоса и пропускает сумму через `master_limiter()` |
| Поток устройства и судья | `src/audio/audio_system.h:26-66`, `audio_system.cpp:20-58, 202-336` | `audio_feed` кормит SDL3 с потока `SDLAudioP15`; `update()` считает `sound_eval_noise`/`sound_eval_point` без замка и обновляет микшер под `SDL_LockAudioStream` |
| DSP-примитивы | `src/audio/dsp_math.h:14-127` | Готовые `splitmix32`, `fast_tanh`, `master_limiter`, `OnePoleLp` и `StateVariableFilter` (LP/BP/HP/Notch, zero-delay TPT) |
| Выкрики толпы | `src/game/speech.h:20-114`, `speech.cpp:94-260` | 13 корзин `SpeechSituation`, радиус `kSpeechRange = 6.0f`, кулдаун `kSpeechCooldownTicks = 375` (3 с), `speech_say()` отдаёт `const char*` и `outIndex` |
| Диалоги | `src/game/conversation.h:18-70`, `conversation.cpp:114-168, 235-251` | `say_node()` вызывает `dialogue_text(st.node, faction)` один раз при входе в узел; `kDialogueCount = 284`, `kDialogueNodeRows = 1539`, `kDialogueAnswerCount = 345` (`dialogue_table.h:20-22`) |
| Пол, возраст, противогаз | `src/game/npc_pool.h:290-318`, `src/game/body_mesh_table.h:50-64`, `src/game/equip.h:44,80` | `NpcPool` хранит `faction()`, `age()`, `sex()`; `kSilhouettes` делит тела на `resident_m` (`'m'`) и `resident_f` (`'f'`); `head_gasmask` = меш 14, слот головы = `kSenseSlot` (`FormRole::Sense`) |
| Настройки и конфиг | `src/app/settings_ui.h:23-64`, `settings_ui.cpp:575-594, 724-970` | `UiConfig` читает и пишет `ui.cfg` (`vol_master`, `vol_sfx`, `vol_ambient`); вкладка `tab_audio` крутит три ползунка громкости |

---

## 2. Контейнер `voice_<lang>.vpk` (`GH2VPK1`) и lock-free декодер `libopus`

Офлайн-конвейер (`Docs/VOICEOVER_PRODUCTION_RUNBOOK.md:36-41`) кодирует все утверждённые дубли в чистый поток `Opus 48 кГц моно` (24–32 кбит/с VBR, размер фрейма 20 мс = 960 сэмплов) и пакует в один индексный файл `assets/voice/voice_<lang>.vpk`.

### 2.1. Бинарная схема `GH2VPK1`

Формат проектируется под прямое отображение в память (`mmap` на POSIX / `MapViewOfFile` на Windows) и мгновенный бинарный поиск по отсортированному `clipKey` без разбора JSON и без кучи:

```cpp
struct VoicePackHeader {
    char magic[8];            // "GH2VPK1\0"
    std::uint16_t version;    // 1
    std::uint16_t flags;      // бит 0: VBR, бит 1: содержит gender-дубли
    char lang[4];             // "ru\0\0", "en\0\0"
    std::uint32_t entryCount; // число записей в отсортированном индексе
    std::uint32_t indexOffset;// смещение массива VoicePackEntry от начала файла (выровнено по 16 Б)
    std::uint32_t dataOffset; // смещение сырых Opus-пакетов (выровнено по 64 Б)
    std::uint32_t headerCrc32;// CRC32 заголовка и таблицы индекса
};
static_assert(sizeof(VoicePackHeader) == 32);

struct VoicePackEntry {
    std::uint64_t clipKey;    // FNV-1a/SipHash от (tableKind, stableKey, voiceId, genderTag)
    std::uint32_t dataOffset; // смещение относительно header.dataOffset
    std::uint32_t byteSize;   // длина блока фреймов [u16 frameBytes][opus payload]...
    std::uint16_t durationMs; // точная длительность клипа для квот и субтитров
    std::uint8_t  voiceIdx;   // индекс 0..11 по Docs/voiceover/voice_cast.csv
    std::uint8_t  genderTag;  // 0 = neutral, 1 = male ('m'), 2 = female ('f')
};
static_assert(sizeof(VoicePackEntry) == 24);
```

Внутри блока данных клип хранится без обёртки Ogg-страниц: подряд идут пары `uint16_t packetBytes` + сырой пакет Opus на 20 мс (`<= 128` байт). Такая упаковка убирает парсер `libogg`, сокращает оверхед контейнера до 0.8% и даёт прямой вход в `opus_decode_float()`.

Стабильный ключ `clipKey` (`uint64_t`) строится не от номера строки CSV (`row_idx`) и не от текста фразы, а от стабильного идентификатора — добавление или перестановка строк в `data/*.csv` не сдвигает ни одного клипа в `GH2VPK1`:
- Для `dialogue_nodes.csv`: `FNV1a64("dlg|" + node_id + "|" + faction_or_any + "|" + voice_id + "|" + genderTag)`.
- Для `speech_lines.csv`: при переносе в S27.4 вводится колонка `id` (`sp_<sit>_<hash8>`), чтобы правка запятых и новые строки не ломали `clipKey`.
- Для объявлений Самосбора и радио: `FNV1a64("pa|" + cue_id + "|any|pa_soviet_announcer|0")`.
- **Откат при отсутствии клипа (graceful fallback):** если `clipKey` не найден в отсортированном индексе `GH2VPK1` (например, мод или новая строка до пересборки пакета), `VoiceDirector` молча пропускает постановку в декодер, без краша, без ложного лога в горячем цикле и без подмены чужой репликой; игрок видит обычный текст субтитра.

### 2.2. Изоляция аудио-потока `SDLAudioP15` (0 аллокаций, 0 мьютексов, 0 I/O)

Главный риск `mmap` в реальном времени заключается в том, что чтение холодной страницы файла внутри колбэка `audio_feed` (`src/audio/audio_system.cpp:20-22`) способно остановить аудио-поток ОС на 5–20 мс и вызвать треск. Чтобы этого не случилось, декодирование `libopus` отделяется от `AudioMixer::mix_frames()` через SPSC-кольцо фиксированного размера:

```text
[Сим-тик / AudioSystem::update]         [Поток VoiceDecodeWorker]           [Колбэк SDLAudioP15: mix_frames]
  читает EventBus::SpeechLine     --->   берёт заявку из SPSC CmdRing  --->  читает PCM из SPSC PcmRing[6]
  проверяет квоты VoiceDirector          читает mmap voice_<lang>.vpk        ресемплит pitch 0.96..1.04
  считает AcousticEval (16 полос)        вызывает opus_decode_float()        применяет DSP маски / PA
  кладет Eval по serial (atomic)         пишет 960 float в PcmRing[i]        накладывает 4-полосный EQ
                                                                             панорамирует -> master_limiter()
```

Устройство памяти `VoiceBus` без единой аллокации после `AudioSystem::init()`:
- `kMaxVoiceChannels = 6`: фиксированный массив `VoiceChannel channels_[6]`.
- Память 6 декодеров `libopus`: `alignas(16) std::uint8_t opusMem_[6][24576]` (размер сверяется на старте через `opus_decoder_get_size(1)` <= 24576, инициализация через `opus_decoder_init()`, без `opus_decoder_create()`).
- 6 SPSC-колец `PcmRing`: по `4096` float-сэмплов (`85.3 мс` запаса при 48 кГц = 4 фрейма Opus), индексы `writePos` и `readPos` в `std::atomic<std::uint32_t>` на отдельных 64-байтных кэш-линиях.
- Метаданные акустики (`apparentPos`, 4 сведённых полосы `eqBand[4]`, `gainL`, `gainR`, `audible`) передаются из `AudioSystem::update()` через двойной буфер (seqlock / `std::atomic<uint32_t> seq`) без вызова `SDL_LockAudioStream` на голосовой шине.
- При обгоне/просадке диска (пустое кольцо) канал выдаёт 64-сэмпловый микро-фейдаут в ноль без щелчка и ждёт следующую порцию.

---

## 3. Постоянство голоса за `NpcId` и совпадение с 3D-полом

Игрок мгновенно ловит фальшь, когда один и тот же житель в ушанке отвечает басом, а через 10 секунд кричит женским или чужим голосом. Поэтому голос и высота выводятся чистой функцией тождества записи `(NpcId, faction, sex, age)` и остаются неизменными всю жизнь жителя без расширения формата сейва.

### 3.1. Привязка 12 профилей каста (`Docs/voiceover/voice_cast.csv`)

1. **Определение пола тела:** на воплощённом теле читается `kSilhouettes[app.silhouette].wearerSex` (`src/game/body_mesh_table.h:50-53`: `'m'` для `resident_m`, `'f'` для `resident_f`), а при отсутствии компонента `Appearance` берётся `NpcPool::sex(npc)` (`src/game/npc_pool.h:318`).
2. **Детерминированный выбор `voice_id`:** хеш `h = hash2(npcId, kVoiceCastSalt)` (`src/core/rng.h`) выбирает профиль строго внутри пула `(faction, sex)`:
   - `CITIZENS` + `'m'`: при `NpcPool::age(npc) >= 52` (`npc_pool.h:316`) выбирается `cit_m_old`, иначе `cit_m_tired` (30% старших 45–51 тоже уходят в `cit_m_old` по `h`).
   - `CITIZENS` + `'f'`: `cit_f_sharp`.
   - `LIQUIDATORS`: `liq_m_cmd` или `liq_m_grit` по биту `h & 1` (у женского силуэта в броне ликвидатора подмешивается верхняя граница питча либо выделяется `liq_f` при расширении каста).
   - `SCIENTISTS`: `'m'` → `sci_m_nervous`, `'f'` → `sci_f_dry`.
   - `CULTISTS`: `'m'` → `cul_m_hush`, `'f'` → `cul_f_hush`.
   - `WILD`: `'m'` → `wld_m_raspy`, `'f'` → `wld_f_feral`.
   - `PA / Самосбор`: всегда `pa_soviet_announcer`.
3. **Постоянный сдвиг высоты (`pitch`):** `pitch = pitchMin + (pitchMax - pitchMin) * hash01(npcId, kVoicePitchSalt)`, зажатый в коридоре `0.96..1.04` (границы заданы в `Docs/voiceover/voice_cast.csv`). Из 12 базовых актёров без мультяшных искажений вырастают 40–50 узнаваемых голосов этажа.
4. **Согласование грамматического рода (связка с `NEON-54`):** в индексе `GH2VPK1` поле `genderTag` маркирует реплику (`0` — нейтральная, `1` — мужской род в тексте, `2` — женский). В русской локализации `VoiceDirector` и `speech_say` не отдают реплику с `genderTag == 1` женскому силуэту и с `genderTag == 2` мужскому; в английской версии большинство реплик идут с `genderTag == 0`.

---

## 4. Акустика стен `AcousticEval` и DSP противогаза / рупора

Все 3 476 реплик и 12 актёров пишутся в сухом чистом звуке (`dry`). Характер маски, громкоговорителя и бетонных перекрытий рассчитывает движок в реальном времени на базе примитивов `src/audio/dsp_math.h` и судьи `src/game/sound_field.h`.

### 4.1. Цепочка обработки одного сэмпла `VoiceChannel`

1. **Питч-ресемплер (0 аллокаций):** канал читает из `PcmRing` с дробным шагом `phase += voice.pitch` (линейная интерполяция между `s[i]` и `s[i+1]`). На узком коридоре `0.96..1.04` искажения гармоник ниже −45 дБ, что незаметно на речи.
2. **Источник — противогаз (`VoiceDspMode::Gasmask`):**
   - Триггер в `AudioSystem::update()`: на говорящем `Appearance::headMesh == 14` (`head_gasmask`, `src/game/body_mesh_table.h:59`) либо предмет в `kSenseSlot` (`src/game/equip.h:44`) несёт тег газозащиты.
   - Фильтрация: `svfHp.process_hp(x)` (300 Гц, Q = 0.75) → `svfLp.process_lp(x)` (2400 Гц, Q = 0.90) → лёгкий резонанс резины `svfRes.process_bp(x) * 0.25f` (950 Гц, Q = 2.2) → мягкое насыщение `fast_tanh(x * 1.35f)` (`src/audio/dsp_math.h:29-34`).
   - Клапан выдоха: при старте фразы (`ageSamples < 120`, 2.5 мс) и при её завершении подмешивается синтетический щелчок клапана (`splitmix32_fsym` через `SVF BP 1800 Гц` с экспоненциальным спадом).
3. **Источник — рупор Самосбора (`VoiceDspMode::PaHorn`):**
   - Слот 1 (`pa_soviet_announcer`): `SVF HP 450 Гц` → `SVF LP 3000 Гц` → `fast_tanh(x * 2.2f)` → короткое коридорное эхо из предвыделенного кольца `paEcho_[4096]` (задержка 45 мс = 2160 сэмплов, обратная связь 0.28, спад верхов через `OnePoleLp` на 1800 Гц).
4. **Окклюзия бетонных стен из `AcousticEval` (16 полос → 4 полосы EQ):**
   - Судья `sound_eval_point()` (`src/game/sound_field.h:72-86`) и функция `hear()` (`src/audio/audio_system.cpp:33-50`) уже возвращают `AcousticEval::band[16]` на логарифмических центрах `40..16000 Гц`.
   - Считать 16 полосовых фильтров на каждый из 6 речевых каналов дорого (`96 SVF` на сэмпл). Вместо этого `AudioSystem::update()` усредняет 16 полос в 4 речевые октавы:
     * Полоса 0 (суб/гул бетона): полосы `0..3` (`40..180 Гц`),
     * Полоса 1 (основной тон голоса): полосы `4..7` (`180..750 Гц`),
     * Полоса 2 (разборчивость гласных и согласных): полосы `8..11` (`750..3200 Гц`),
     * Полоса 3 (воздух и шипящие): полосы `12..15` (`3200..16000 Гц`).
   - В `mix_frames()` 4 параллельных `StateVariableFilter` на канал (`24 SVF` суммарно) взвешивают речевой PCM по этим 4 коэффициентам. За 10 см бетона полосы 2–3 падают на 28–36 дБ, а полоса 0–1 проходит глухим гулом — в точном согласии с физикой ЗВ2в (`core-closure.md:259, 294-296`).
5. **Панорама и задержка полёта звука:**
   - Задержка `delaySamples` (`pathM / 343 м/с`, `audio_types.h:43`) отсчитывается перед стартом чтения `PcmRing`.
   - `spatial_pan_gain(listenerPos, basis, apparentPos, gain, gainL, gainR)` (`src/audio/spatial_audio.h:11-13`) разводит канал в стерео.
   - Голосовая шина умножается на `live_.voiceGain` и складывается с `hopL_`/`hopR_` перед `master_limiter(sum * live_.masterGain)` (`src/audio/audio_mixer.cpp:401-405`).

---

## 5. Анти-какофония: квоты, приоритеты и приглушение толпы

На плотном этаже живёт до 380 тел. Когда включается сирена Самосбора, десятки жильцов одновременно входят в `SpeechSituation::Hide` или `Fog` (`src/game/speech.cpp:135-138`). Без жёсткого арбитража 6 каналов мгновенно забьются наложенными криками. Арбитраж живёт в `VoiceDirector` внутри `src/audio/` и работает до постановки заявки в `VoiceDecodeWorker`.

| Слот | Назначение | Приоритет | Правило вытеснения и квота |
|---|---|---:|---|
| 0 | Активный диалог (`conversation.cpp`) | 100 | Выделенный слот; новая реплика диалога перехватывает слот с кроссфейдом 15 мс; толпа не вытесняет |
| 1 | Рупор Самосбора / радио (`pa_soviet_announcer`) | 90 | Выделенный слот; 1 оповещение на этаж; при старте не конкурирует с толпой |
| 2–5 | Смерть / ранение (`WOUNDED`, `NpcDied`) | 110 (для своего `NpcId`) / 80 (в пуле) | Мгновенно перебивает любой слот того же `NpcId` (включая диалог или быт) с 15-мс фейдаутом |
| 2–5 | Бой и активный туман (`COMBAT`, `FOG`) | 70 | Не более 2 одновременных голосов ближе 8 м; кулдаун класса на этаже 1.2 с |
| 2–5 | Страх, тревога, отбой (`FEAR`, `HIDE`, `AFTER`) | 50 | Вытесняется боем и раной; кулдаун класса на этаже 1.8 с |
| 2–5 | Быт, нужды, работа, трёп (`AMBIENT`..`WORK`) | 20 | Не более 1 фонового голоса ближе 6 м; кулдаун класса на этаже 3.5 с |

Дополнительные правила чистоты эфира:
1. **Правило прерывания одного говорящего (`Per-NpcId Preemption`, без аллокаций и блокировок):** один и тот же `NpcId` не говорит две реплики одновременно. Если жилец уже занимает слот `k` с приоритетом `P_old`, и приходит новая заявка того же `NpcId` с `P_new > P_old` (например, `AMBIENT` 20 → `WOUNDED` 110 или `FOG` 70; или новая фраза диалога 100 поверх старой 100):
   - `VoiceDirector` не выделяет второй слот, а переиспользует слот `k`: ставит атомарный флаг `fadeOutSamples = 720` (15 мс при 48 кГц) и публикует `CmdPreempt{slot=k, newClipKey, newSerial}` в lock-free `CmdRing`.
   - `VoiceDecodeWorker` сбрасывает `opus_decoder_ctl(OPUS_RESET_STATE)` и начинает декодировать новый клип в теневой сегмент того же `PcmRing[k]`.
   - В `mix_frames()` (поток `SDLAudioP15`) канал плавно уводит старый хвост за 720 сэмплов в ноль без щелчка и сразу переключает `readPos` на новый `serial`. Заявка того же `NpcId` с `P_new < P_old` молча отбрасывается.
2. **Кулдаун дистанции:** в радиусе `< 8 м` от камеры одновременно звучат не более 2 пространственных выкриков (слоты 2–5). Остальные 2 слота пула обслуживают дальние крики за стенами и коридорами (8–28 м), создавая живую глубину без каши прямо в ушах.
3. **Ducking под диалог и PA:** пока активен слот 0 (диалог), громкость слотов 2–5 плавно снижается до `0.35` (−9 дБ) с атакой 120 мс и возвратом 300 мс. Пока гремит слот 1 (рупор Самосбора), бытовые реплики (`Priority 20`) не стартуют.
4. **Порог слышимости:** до выделения слота `VoiceDirector` проверяет `can_reach_floor(sourceDb, direct)` (`src/audio/audio_system.cpp:60-62`, для речи 65 дБ, для крика 82 дБ). Неслышные вдали выкрики не тратят декодер.
5. **Анти-воллхак субтитров (связка с `AcousticEval::audible`):** выкрик толпы (`SpeechSituation`) попадает в оверлей субтитров строго после проверки `AcousticEval::audible && heard.peak > kSubtitleFloorGain`. Если говорящего отделяют бетонные перекрытия и его голос утонул ниже порога слуха (`kHearingFloorDb = 30.0f`, `sound_field.h:35`), субтитр не всплывает — в режиме «Русский голос + английские субтитры» текст не превращается в радар врагов сквозь стены. Исключение — активный диалог в слоте 0 и рупор Самосбора в слоте 1, когда сигнал PA дошёл до комнаты игрока.

---

## 6. Единая дверь локализации `CANON.md` S27.4 (`textLang` + `voiceLang`)

По `CANON.md:3668-3675` (S27.4), каждая видимая игроку строка обязана жить в таблице данных с колонкой на язык и выдаваться одной функцией без литералов в C++. Вторым требованием игроков на Steam служит независимость языка субтитров от языка речи («Русская озвучка + английские субтитры»).

### 6.1. Табличный слой `lang_table` (ступень `T`)

Вводится лёгкий заголовок `src/game/lang_table.h` (ступень `T` в `tools/ladder_rungs.txt`, не включает ни одной ступени выше каркаса):

```cpp
namespace giga::game {

enum class TextLang : std::uint8_t { Ru = 0, En = 1, Count };
enum class VoiceLang : std::uint8_t { Ru = 0, En = 1, Off = 2, Count };

struct LangString {
    const char* text[static_cast<std::size_t>(TextLang::Count)];
};

TextLang current_text_lang() noexcept;
void set_text_lang(TextLang lang) noexcept;

inline const char* loc_pick(const LangString& s, TextLang lang = current_text_lang()) noexcept {
    const std::size_t i = static_cast<std::size_t>(lang);
    const char* p = (i < static_cast<std::size_t>(TextLang::Count)) ? s.text[i] : nullptr;
    return (p && *p) ? p : s.text[0]; // откат на RU, если строка пуста
}

} // namespace giga::game
```

Интеграция в генераторы таблиц (`tools/gen_speech_table.py`, `tools/gen_dialogue_table.py` и далее `items`/`quests`/`perks`):
1. Готовые переводы `assets/lore/speech_lines_en.csv` (1 937 строк), `assets/lore/dialogue_nodes_en.csv` (1 539 строк) и `assets/lore/dialogue_answers_en.csv` (345 строк) сливаются колонкой `text_en` / `en` в `data/*.csv` отдельным согласованным шагом после снятия заморозки заголовков.
2. `kSpeechText` (`src/game/speech.h:59`) и `kDialogueNodes`/`kDialogueAnswerText` (`src/game/dialogue_table.h`) переходят с `const char*` на `LangString` (или пару массивов `kSpeechTextRu`/`kSpeechTextEn`, чтобы `speech_text(index)` и `dialogue_text(node, faction)` прозрачно читали `current_text_lang()`).
3. Все слоты `{item}`, `{n}`, `{debt}`, `{bark}`, `{stake}`, `{a}`, `{b}`, `{my}`, `{paid}`, `{their}` в `say_node()` (`src/game/conversation.cpp:125-166`) подставляются поверх выбранного `TextLang` тем же кодом без дублирования парсера; `item_name(st.item)` также отдаёт имя через `loc_pick()`.

### 6.2. Раздельные настройки в `UiConfig` и `settings_ui.cpp`

В `UiConfig` (`src/app/settings_ui.h:23-64`) добавляются три поля с обратной совместимостью `ui.cfg`:
- `int textLang = 0;` (ключ `ui.cfg`: `text_lang`, `0 = Русский`, `1 = English`)
- `int voiceLang = 0;` (ключ `ui.cfg`: `voice_lang`, `0 = Русский`, `1 = English`, `2 = Выкл`)
- `float volVoice = 1.0f;` (ключ `ui.cfg`: `vol_voice`, пишет в `AudioConfig::voiceGain`)

Поведение в интерфейсе (`src/app/settings_ui.cpp:575-617`):
- Во вкладке `tab_audio` (`settings_ui.cpp:582-586`) добавляется ползунок `Голос` (`c.audio->voiceGain`) и комбобокс `Язык озвучки` (`Русский` / `English` / `Выкл`). Смена `voiceLang` безопасно останавливает 6 речевых каналов и переоткрывает `mmap` на `assets/voice/voice_<lang>.vpk` без перезапуска игры.
- Во вкладке `tab_game` (`settings_ui.cpp:596-617`) добавляется комбобокс `Язык текста` (`Русский` / `English`). Смена вызывает `game::set_text_lang(...)` мгновенно.
- Комбинация `text_lang 1` + `voice_lang 0` включает режим «Русская озвучка + английские субтитры».

---

## 7. Совместимость с Лестницей S33, Базисом S34 и план ветки `marko/core-voice-playback`

Ветка не нарушает ни одного инварианта `CANON.md` S33–S35:
- **Направление зависимостей (`CANON.md:4379-4381`):** `core < world < ecs < sim < game < audio < app`. Ни `src/game/speech.cpp` (`L7`), ни `src/game/conversation.cpp` (`L8`) не включают заголовки `src/audio/`.
- **Канал наверх — только факт в шину (`CANON.md:4367-4370`):** при выборе фразы `speech_say()` (или вызывающий слой в `L7`) и `say_node()` (`L8`) публикуют `EventType::SpeechLine` в `EventBus` (ступень `B`, 24 байта `GIGA_ROW_BYTES(Event, 24)` в `event_bus.h:100`):
  * `d` (`u16`): `flags` (`bit 0`: dialogue vs bark, `bit 1`: PA, `bits 2..5`: `SpeechSituation`),
  * `a` (`u32`): `NpcId` говорящего,
  * `b` (`u32`): `lineIndex` (индекс `speech_lines` или `dialogue_nodes` + `voice`),
  * `c` (`u32`): `packedPos` или `Entity` для чтения `Transform`/`Appearance`/`Equipped`.
- **`src/audio/` остаётся тупиком:** `AudioSystem::update()` читает `const EventBus&`, `const Registry&` (`Transform`, `Appearance`, `Equipped`) и `const NpcPool&` (`faction`, `sex`, `age`), не записывая ни одного столбца симуляции (`+0` `writers`, `up = 0`, `cycles = 0`).
- **Агностичность базиса S34:** `AudioMixer` и `VoiceBus` не знают имён фракций, этажей или сюжета; кастинг `voice_id`, `pitchMin..pitchMax` и флаги DSP приходят из таблицы `voice_cast.csv` и индекса `GH2VPK1`.

### Порядок внедрения ветки `marko/core-voice-playback` (4 атомарных шага)

1. **Шаг 1 (S27.4 таблицы):** добавить `src/game/lang_table.h` (`T`), влить колонки `text_en`/`en` из `assets/lore/*_en.csv` в `data/speech_lines.csv`, `data/dialogue_nodes.csv`, `data/dialogue_answers.csv`, обновить `gen_speech_table.py` и `gen_dialogue_table.py`, проверить `tables_fresh` и `ctest`.
2. **Шаг 2 (контейнер и декодер):** подключить `libopus` (BSD) отдельной целью CMake, добавить `src/audio/voice_pack.{h,cpp}` (`GH2VPK1` + `mmap`) и `src/audio/voice_bus.{h,cpp}` (6 каналов, SPSC `PcmRing`, `VoiceDecodeWorker`, 0 аллокаций в колбэке).
3. **Шаг 3 (акустика, DSP, арбитраж):** подключить `VoiceBus` в `AudioMixer::mix_frames()` (4-полосный EQ из `AcousticEval`, `Gasmask` DSP, `PaHorn` DSP, `ducking`) и `VoiceDirector` в `AudioSystem::update()` (квоты на 380 телах, постоянство `NpcId` + `wearerSex`).
4. **Шаг 4 (настройки и верификация):** добавить `text_lang`, `voice_lang`, `vol_voice` в `settings_ui.{h,cpp}`, прогнать `python3 tools/code_map.py --core`, `ctest --no-tests=error` и живую проверку на этаже 6 под Самосбором (замер CPU колбэка и отсутствие щелчков при 380 телах).
