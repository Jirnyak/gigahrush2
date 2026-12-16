# Отчёт слота W2A9 · волна 2 · audio-audit-wav (T2-MED)

Слот F3 роя GigaHrush 2. Скоуп: аудит `data/sounds/**/*.wav` + PROVENANCE.csv + soundscapes/siren/horror. `src/audio/**` не тронут. Все тикеты READ-ONLY — файлы `data/sounds/**` не менялись.

## Сводка

| TICKET | FILES | VERIFIED | NOTES |
|---|---|---|---|
| GH2-0743 | `reports/wav_format_audit.md` | python3 `wave`+`struct` RIFF-разбор всех 222 WAV: TOTAL=222, OK=85, BAD=137 | Отклонения двух родов: `shots/` 18 файлов 24-bit WAVE_FORMAT_EXTENSIBLE; `steps/` 119 из 120 стерео 44,1 кГц (эталонный один — `concrete_05`) |
| GH2-0744 | `reports/wav_loudness_audit.md`, `reports/wav_loudness_full.csv` (222 строки) | python3+numpy полная выборка: peak/rms/dc/head/tail по каждому файлу | Клиппинга 0 (максимум −0.0 dBFS); 34 файла с выбросами: DC-смещение в `steps/concrete_*`+`parquet_*` (до 0.054 у `parquet_06`), стартовые клики −13.8 dBFS в 4 `shots/shell_*` |
| GH2-0745 | `reports/wav_steps_balance_audit.md` | python3+numpy RMS, стерео→моно, медианы и разброс 10 групп | Условие «нет скачков > 3 дБ» НЕ выполнено: 26 выбросов в 8 группах из 10; parquet 14.2 дБ, concrete 11.9 дБ разброса. Межгрупповой порядок физичен |
| GH2-0746 | `reports/wav_provenance_audit.md` | python3 sha256 диска ↔ `wav_sha256`, разбор `license`/`sources` | Покрытие НЕ полное: 222 WAV, 84 строки, 138 сирот (steps 120 + shots 18). Существующие строки чисты: 0 битых хешей, 0 не-CC0 лицензий, 0 строк без URL |
| GH2-0747 | `reports/ogg_audit.md` | python3+ffprobe: 20 OGG, 44,1 кГц, по 30.09 с, 10.8 МиБ; сверка с PROVENANCE.csv и `data/sounds.csv` | 0 из 20 в PROVENANCE.csv, движком не зовутся (в `data/sounds.csv` ссылок нет). Рекомендация: не тащить в Steam-депо без лицензии — архивировать или легализовать под ЗВ6 |
| GH2-0749 | `reports/wav_siren_horror_spectrum.md` | python3+numpy БПФ полной выборки, энергия полос 40–250 Гц / 250–2000 Гц / 2–8 кГц / >8 кГц | Перегруза нет (peak −1.8…−3.2 dBFS), >8 кГц пусто у всех — ВЧ-визга нет. Сирены НЧ (40–99 % в 40–250 Гц), шёпоты 67–75 % в 2–8 кГц (норма) |

## Итог по банку

- Эталон `PCM 16-bit mono 48k` держат 85 из 222 (38 %). Перековка `shots/`+`steps/` (137 файлов) закрывает сразу три долга: формат (0743), сиротство реестра (0746) и внутригрупповой баланс шагов (0745) — делать одной перековкой.
- `soundscapes/*.ogg` — 10.8 МиБ без лицензии и без вызова из движка: кандидат на архив или легализацию под ЗВ6 (0747).

## Дефекты ядра / Core RFC

Не найдено. `src/audio/**` и `tools/` не открывались; замеры — чистый python3 поверх файлов.

## Коммиты

- `f81a25d` feat(swarm/W2A9): GH2-0743..0744 аудит WAV-банка — форматы и громкость
- `fac2a85` feat(swarm/W2A9): GH2-0745 баланс громкости 10 групп шагов
- `34d5f41` feat(swarm/W2A9): GH2-0746 аудит покрытия PROVENANCE.csv
- `26225a3` feat(swarm/W2A9): GH2-0747 инвентаризация 20 OGG soundscapes
- `e1f33c4` feat(swarm/W2A9): GH2-0749 спектры сирен и ПСИ-шёпотов
