# GigaHrush 2 — Steam Clean-Room Release-Readiness Audit (`THETA-6`)

- **Base HEAD:** `b5e3ac55` (+ working tree `ETA-1..6`)
- **Platform audited:** Windows x64 MSVC Release (`build-win/gigahrush2.exe`) + macOS packaging rules in `cmake/GigaPackaging.cmake`
- **Scope:** Read-only audit of `cmake/GigaPackaging.cmake`, `assets/gigahrush2.rc`, `CMakeLists.txt`, runtime path resolvers (`src/app/app_paths.cpp`, `src/app/main.cpp`, `src/app/bloknet_ui.cpp`, `src/render/{material_textures,body_atlas,imgui_layer,vk_device}.cpp`, `src/audio/audio_system.cpp`), and PE imports (`dumpbin /dependents`).

---

## 1. Clean-Room Runtime Manifest (Outside `C:\gigahrush2`)

| Artifact / Asset | Packaged by `cmake/GigaPackaging.cmake` | Runtime Resolver & Probe | Clean-Room Status |
|---|---|---|---|
| `gigahrush2.exe` | `install(TARGETS gigahrush2 RUNTIME DESTINATION .)` (`:115-117`) | Entry `mainCRTStartup` under `GIGA_WIN32_SUBSYSTEM=ON` (`:71-76`) | **PASS** (requires `-DGIGA_RELEASE_PACKAGE=ON`) |
| `SDL3.dll` (2.72 MB), `ktx.dll` (2.03 MB) | `install(FILES $<TARGET_RUNTIME_DLLS:gigahrush2> DESTINATION .)` (`:161-163`) | Verified via `dumpbin /dependents build-win/gigahrush2.exe` | **PASS** (both DLLs copied next to `.exe`) |
| MSVC CRT (`MSVCP140.dll`, `VCRUNTIME140*.dll`) | `GIGA_BUNDLE_CRT` defaults to `OFF` (`:20-21`, `:164-167`) | System CRT / Steam Common Redistributables | **ACTION REQUIRED** — Enable *VC++ 2015–2022 Redist (x64)* in Steamworks App Admin (or pass `-DGIGA_BUNDLE_CRT=ON` for standalone ZIP) |
| `vulkan-1.dll` | System GPU driver | Loaded by OS loader | **PASS** (GPU driver prerequisite; see Finding #4 for missing-driver UX) |
| `shaders/*.spv` (21 files; `bitmask_stand.comp.spv` excluded in release) | `install(FILES ${_giga_pkg_spv_files} DESTINATION "${_giga_res_prefix}shaders")` (`:119-126`) | `src/app/main.cpp:274-278` -> `app_paths.cpp:403-437` (`SDL_GetBasePath()/shaders`, probes `prop.frag.spv`) | **PASS** (hits `<exe>/shaders/` first; never touches `C:/gigahrush2`) |
| `data/textures/*.ktx2` (112+ files incl. `body_atlas.ktx2`) | `install(DIRECTORY data/textures/ ... FILES_MATCHING PATTERN "*.ktx2")` (`:128-132`) | `material_textures.cpp:98-133` (`SDL_GetBasePath()/data/textures`), `material_textures.cpp:935` -> `BodyAtlas::init` (`ktxFOpenUTF8` in `ktx-src/lib/texture.c:412`) | **PASS** (UTF-8 safe on Windows; `BodyAtlas::init` degrades gracefully to 1x1 dummy if missing) |
| `assets/fonts/JetBrainsMono-Regular.ttf` + `LICENSE.txt` | `install(DIRECTORY assets/fonts/ ...)` (`:144-152`) | `imgui_layer.cpp:184-196` (`SDL_GetBasePath()/assets/fonts/JetBrainsMono-Regular.ttf` via `fopen_utf8`) + system fallbacks | **PASS** |
| `assets/lore/bloknet_{board,feed}.tsv` | `install(DIRECTORY assets/lore/ ... PATTERN "*.tsv")` (`:154-159`) | `bloknet_ui.cpp:304-322` -> `app::resolve_resource_dir(..., "assets/lore", SDL_GetBasePath(), ...)` | **PASS** |
| `data/sounds/**/*.{wav,ogg,opus,flac}` | `install(DIRECTORY data/sounds/ ...)` (`:134-142`) | `audio_system.cpp:73-85` (`SDL_GetBasePath()/data/sounds`), `SDL_LoadWAV` (`:146`) | **PASS on Win** (see Findings #3 & #5) |
| Saves / configs / logs (`run.sav`, `lightvis/`, `crash.log`, `.keys`, `.ui`) | Runtime writable user dir | `main.cpp:332-334` (`SDL_GetPrefPath("TenevikGames", "gigahrush2")`) + `probe_dir_writable` (`app_paths.cpp:140-156`) | **PASS** (read-only `Program Files (x86)` install dir is never written to) |
| CPUID AVX2 Guard | `giga_cpuid_guard` isolated static lib without `/arch:AVX2` & without IPO (`:23-59`) | `main.cpp:283` calls `cpuid_require_avx2()` -> `MessageBoxW` (`cpuid_guard.cpp:139`) | **PASS** |

---

## 2. Concrete Findings & Action Items

1. **[HIGH] `assets/gigahrush2.ico` is untracked in git (`?? assets/gigahrush2.ico`, 102,982 bytes):**
   - `cmake/GigaPackaging.cmake:85-89` only defines `GIGA_APP_ICON_RC_PATH` for `assets/gigahrush2.rc:19-21` if `assets/gigahrush2.ico` exists in the source tree.
   - Until committed, clean CI clones will compile `gigahrush2.exe` with the generic default Windows icon.
   - **Action:** Stage & commit `assets/gigahrush2.ico` (class `open` in `tools/core_boundary.txt`).

2. **[MEDIUM] `GIGA_RELEASE_PACKAGE` defaults to `OFF` & Steamworks Redistributable requirement (`cmake/GigaPackaging.cmake:16-21`):**
   - Default configure produces `/SUBSYSTEM:CONSOLE` without `.rc` version/icon metadata and without `CPack` ZIP/DMG targets.
   - `GIGA_BUNDLE_CRT=OFF` leaves `MSVCP140.dll` / `VCRUNTIME140*.dll` unbundled.
   - **Action:** Release build pipeline MUST invoke `-DGIGA_RELEASE_PACKAGE=ON` (plus `-DGIGA_BUNDLE_CRT=ON` for non-Steam standalone archives, or check VC++ 2015-2022 x64 Redistributable in Steamworks Depot config).

3. **[MEDIUM] `src/audio/audio_system.cpp:73-85` misses `../Resources/data/sounds` & uses ANSI `std::getenv`:**
   - Unlike `app_paths.cpp:418`, `imgui_layer.cpp:189`, and `material_textures.cpp:109`, `resolve_sound_dir()` only checks `{"data/sounds", "../data/sounds"}` under `SDL_GetBasePath()` and calls raw `std::getenv("GIGA_SOUND_DIR")` (breaks on non-ASCII Windows paths).
   - *(Note: `src/audio/` belongs to the audio core line — report to audio owner, do not hot-patch from `shell`.)*

4. **[MEDIUM] Silent exit on Vulkan/shader init failure under `/SUBSYSTEM:WINDOWS` (`src/app/main.cpp`):**
   - Only `src/app/cpuid_guard.cpp:139` displays a `MessageBoxW`.
   - When `GIGA_WIN32_SUBSYSTEM=ON` hides `cmd.exe`, fatal startup errors (e.g. outdated GPU driver without Vulkan 1.0, missing `.spv`) only write to invisible `stderr` before returning non-zero.
   - **Action (for `main.cpp` owner):** Add `SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "GigaHrush 2", ...)` on fatal Vulkan/shader init failure before returning.

5. **[LOW] Unreferenced `.ogg` soundscapes in depot (~11.6 MB) & missing macOS `assets/gigahrush2.icns`:**
   - `data/sounds/soundscapes/*.ogg` (20 files) are packaged by `cmake/GigaPackaging.cmake:139`, while `data/sounds.csv` currently binds only `.wav` files and `src/audio/` has no Vorbis/OGG decoder yet (harmless, zero crashes, ~11.6 MB depot overhead until wired).
   - `assets/gigahrush2.icns` does not exist on disk yet (`cmake/GigaPackaging.cmake:99-104` skips it safely, leaving macOS `.app` without an app icon).

---

## 3. Recommended Clean-Room Smoke Test Command (for L1 / CI)
```powershell
cmake -S C:\gigahrush2 -B C:\_gh2_pkg_build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGIGA_RELEASE_PACKAGE=ON -DGIGA_BUNDLE_CRT=ON
cmake --build C:\_gh2_pkg_build --target gigahrush2
cmake --install C:\_gh2_pkg_build --prefix C:\_gh2_cleanroom
# Run from a completely unrelated working directory with no C:\gigahrush2 env vars:
cd $env:TEMP; & C:\_gh2_cleanroom\gigahrush2.exe --shot $env:TEMP\cleanroom_shot.png --frames 120
```
