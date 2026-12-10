# Bundled Release Fonts (`assets/fonts/`)

Self-contained monospace UI font for GigaHrush 2 (Steam Early Access / Windows / macOS / Linux / Steam Deck).
Loaded first by `src/render/imgui_layer.cpp` before any OS system font fallback so Russian Cyrillic, currency (`₽`), and CRT box-drawing glyphs never degrade to `?`.

## Inventory

| File | Family | Version | Format | Size | License | SHA-256 |
|---|---|---|---|---:|---|---|
| `JetBrainsMono-Regular.ttf` | JetBrains Mono Regular | 2.305 (`ttfautohint v1.8.4.7-5d5b`) | Static TrueType (`0x00010000`, non-variable) | 270,224 B | SIL OFL 1.1 (`LICENSE.txt`) | `e6fd0d7e91550b3ed2b735d4312474362c4716edc4fc0577a0f61ed782d5aed1` |

- **Upstream:** https://github.com/JetBrains/JetBrainsMono
- **Copyright:** Copyright 2020 The JetBrains Mono Project Authors
- **Redistribution:** Permitted for commercial Steam distribution under SIL Open Font License 1.1. `cmake/GigaPackaging.cmake` stages both `*.ttf` and `LICENSE.txt` into `<res>/assets/fonts/`.

## Verified Glyph Coverage (`cmap` Binary Table Audit)

Verified directly from the `cmap` table of `JetBrainsMono-Regular.ttf` (1,326 mapped BMP codepoints):

| Range / Glyph | Codepoints | Coverage | Status |
|---|---|---|---|
| Basic Latin (ASCII) | `U+0020..U+007E` | 95 / 95 | PASS |
| Russian Cyrillic (`А–Я`, `а–я`, `Ё`, `ё`) | `U+0410..U+044F`, `U+0401`, `U+0451` | 66 / 66 | PASS |
| Cyrillic Block | `U+0400..U+04FF` | 122 / 256 | PASS |
| Ruble Sign (`₽`) | `U+20BD` | Present | PASS |
| Numero Sign (`№`) | `U+2116` | Present | PASS |
| Russian Punctuation (`«`, `»`, `—`, `–`, `…`, `−`) | `U+00AB`, `U+00BB`, `U+2014`, `U+2013`, `U+2026`, `U+2212` | 6 / 6 | PASS |
| Arrows (`←`, `↑`, `→`, `↓`, `↔`) | `U+2190..U+2194` | 5 / 5 | PASS |
| Box Drawing (CRT frames) | `U+2500..U+257F` | 128 / 128 | PASS |
| Latin Extended-A/B | `U+0100..U+024F` | 169 / 336 | PASS |
