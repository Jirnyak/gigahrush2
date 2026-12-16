# Core RFC: несовпадение типов в `std::min` цикла самосбора (GCC/Linux, блокер сборки)

> **СТАТУС: СНЯТ.** Фикс уже влит хотфиксом (`a7826d0`,
> `std::min<std::uint64_t>` — проверено `sed -n '328p' src/game/samosbor.cpp`
> на актуальном main 2026-12-16). Досье оставлено как документация: оно было
> оформлено по сборке на устаревшей базе (`857b633`), до ребейза на
> `956d513`. Действий владельца core не требует.

Автор: слот F3 (этаж blame, волна 1), 2026-12-16. Файл класса `core` (`src/game/*` вне
`floors/` и `programs/`) — по §2 онбординга рой не правит, оформляется RFC.

## 1. Файл:строка

`src/game/samosbor.cpp:328`

```cpp
const std::uint64_t s1 = std::min(cur.slot, s0 + 4ull);
```

## 2. Воспроизведение

Полная сборка `cmake --build build -j 8` (GCC 14.2, Debian x86-64, песочница Linux,
Release, флаги проекта `-Wall -Wextra -Werror`). Цель `giga_game` падает на
`samosbor.cpp`, до линковки `game_test` дело не доходит — валидация этажей волны 1
(ctest `11/11`) заблокирована для всех Linux-слотов.

## 3. Замер (точный вывод компилятора)

```
src/game/samosbor.cpp:328:38: error: no matching function for call to
'min(const uint64_t&, long long unsigned int)'
  328 |     const std::uint64_t s1 = std::min(cur.slot, s0 + 4ull);
      |                              ~~~~~~~~^~~~~~~~~~~~~~~~~~~~~
note: deduced conflicting types for parameter 'const _Tp'
('long unsigned int' and 'long long unsigned int')
```

Причина: на GCC/Itanium ABI `std::uint64_t` = `unsigned long`, а литерал `4ull` —
`unsigned long long`; выведение шаблона `std::min` требует одинаковых типов.
На MSVC (`build-win`, канонический тулчейн волны) `std::uint64_t` = `unsigned long long`,
поэтому там файл собирается — баг платформенный, но роняет сборку в песочницах Linux.

## 4. Рекомендуемый минимальный дифф (на усмотрение владельца core)

```diff
--- a/src/game/samosbor.cpp
+++ b/src/game/samosbor.cpp
@@ -325,7 +325,7 @@
-    const std::uint64_t s1 = std::min(cur.slot, s0 + 4ull);
+    const std::uint64_t s1 = std::min<std::uint64_t>(cur.slot, s0 + 4ull);
```

(либо `s0 + std::uint64_t{4}`; семантика не меняется, платформонезависимое
явное указание типа аргумента.)

## 5. Статус на волнах

- Волна 1 (F3, GH2-0037..0054): объектники `src/game/floors/blame/*` собираются
  чисто (`-Wall -Wextra`, standalone `-fsyntax-only` PASS), гейты
  `source_rules` / `core_lock` / `ladder` PASS, но полный `ctest` для blame
  заблокирован этим core-багом. Коммит blame запушен в `origin/main` напрямую
  по протоколу слота (CI мёртв).
- Смежные упоминания самосбора в core-RFC: `GH2-0989` (фазы/аудио-хуки) — другой
  вопрос, не дублирует этот.
