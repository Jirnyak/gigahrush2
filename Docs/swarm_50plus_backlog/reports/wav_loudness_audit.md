# GH2-0744 · Замер peak/rms/dc/кликов по всем 222 WAV `data/sounds/`

Слот W2A9, волна 2. READ-ONLY. Замер: python3+numpy, полная выборка сэмплов;
`peak_dBFS = 20·log10(max|x|)`, `rms_dBFS = 20·log10(sqrt(mean(x²)))`, `dc = |mean(x)|`,
клик — амплитуда первых/последних 10 сэмплов (`head`/`tail`, dBFS).
Пороги тикета: выброс = `peak > −0.3 dBFS` ∨ `|dc| > 0.005` ∨ `click > 0.05` (≈ −26 dBFS).

## Итог

- Проверено: **222** файла, полная таблица — `wav_loudness_full.csv` рядом (222 строки).
- Файлов с выбросами: **34** (15 %). Без выбросов: 188.

## Таблица выбросов (34)

| Файл | peak dBFS | dc | head dBFS | tail dBFS | Флаги |
|---|---|---|---|---|---|
| shots/762x39_01 | −0.0 | 0.0008 | 0.0 | 0.0 | peak |
| shots/762x39_05 | −0.1 | 0.0003 | −48.8 | 0.0 | peak |
| shots/762x39_06 | −0.1 | 0.0000 | 0.0 | 0.0 | peak |
| shots/762x39_07 | −0.1 | 0.0006 | −61.6 | 0.0 | peak |
| shots/762x54r_01 | −0.1 | 0.0002 | 0.0 | 0.0 | peak |
| shots/762x54r_02 | −0.0 | 0.0003 | −49.8 | 0.0 | peak |
| shots/762x54r_03 | −0.0 | 0.0001 | −49.8 | 0.0 | peak |
| shots/9x18_01 | −0.0 | 0.0000 | 0.0 | 0.0 | peak |
| shots/9x18_02 | −0.0 | 0.0002 | −77.1 | 0.0 | peak |
| shots/9x18_03 | −0.0 | 0.0002 | −80.7 | 0.0 | peak |
| shots/shell_double_01 | −0.0 | 0.0073 | −13.8 | 0.0 | peak; dc; click_start |
| shots/shell_double_02 | −0.0 | 0.0075 | −13.8 | 0.0 | peak; dc; click_start |
| shots/shell_one_01 | −0.0 | 0.0087 | −13.8 | 0.0 | peak; dc; click_start |
| shots/shell_one_02 | −0.0 | 0.0082 | −13.8 | 0.0 | peak; dc; click_start |
| steps/asphalt_12 | −0.1 | 0.0032 | 0.0 | −84.3 | peak |
| steps/concrete_02 | −0.7 | 0.0422 | 0.0 | 0.0 | dc |
| steps/concrete_03 | −2.8 | 0.0052 | 0.0 | 0.0 | dc |
| steps/concrete_04 | −3.8 | 0.0255 | 0.0 | 0.0 | dc |
| steps/concrete_05 | −0.1 | 0.0079 | 0.0 | −90.3 | peak; dc |
| steps/concrete_06 | −0.3 | 0.0057 | 0.0 | −36.3 | peak; dc |
| steps/concrete_07 | −0.3 | 0.0045 | 0.0 | 0.0 | peak |
| steps/concrete_08 | −3.9 | 0.0333 | 0.0 | 0.0 | dc |
| steps/concrete_09 | −3.5 | 0.0191 | 0.0 | 0.0 | dc |
| steps/lino_01 | −0.0 | 0.0001 | 0.0 | 0.0 | peak |
| steps/lino_09 | −0.1 | 0.0001 | 0.0 | 0.0 | peak |
| steps/lino_10 | −0.1 | 0.0003 | 0.0 | 0.0 | peak |
| steps/lino_11 | −0.0 | 0.0003 | 0.0 | 0.0 | peak |
| steps/parquet_03 | −6.5 | 0.0167 | 0.0 | 0.0 | dc |
| steps/parquet_04 | −5.8 | 0.0141 | 0.0 | 0.0 | dc |
| steps/parquet_05 | −8.1 | 0.0073 | 0.0 | 0.0 | dc |
| steps/parquet_06 | −6.5 | 0.0539 | −90.3 | 0.0 | dc |
| steps/parquet_09 | −5.6 | 0.0213 | 0.0 | 0.0 | dc |
| steps/parquet_10 | −5.7 | 0.0123 | 0.0 | 0.0 | dc |
| steps/parquet_11 | −8.7 | 0.0131 | 0.0 | 0.0 | dc |
| steps/parquet_12 | −4.0 | 0.0240 | 0.0 | 0.0 | dc |

## Чтение

- **Клиппинг (peak ≥ 0 dBFS): 0 файлов.** Все «peak»-флаги — значения −0.0…−0.1 dBFS, это нормированные до погона записи, не перегруз.
- **DC-смещение — главная группа риска:** 19 файлов, почти все `steps/concrete_*` (0.005–0.042) и `steps/parquet_*` (0.007–0.054) + 4 `shots/shell_*` (0.007–0.009). Худшие: `parquet_06` (0.0539), `concrete_02` (0.0422), `concrete_08` (0.0333).
- **Стартовые клики:** 4 файла `shots/shell_*` — head −13.8 dBFS (> −26), щелчок в первом десятке сэмплов.
- Хвостовых кликов: 0 (tail всюду ≤ −36 dBFS, где замерено).
