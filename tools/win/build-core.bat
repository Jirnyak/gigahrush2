@echo off
setlocal EnableDelayedExpansion
rem ---------------------------------------------------------------------------
rem gigahrush2 - core-only build on Windows (MSVC + Ninja). No Vulkan SDK needed.
rem
rem Builds giga_core, giga_game (every floor module), the gates and giga_headless:
rem about half the compile units of the full tree, no shaders, no SDL/ImGui/KTX.
rem Use it for commits that touch only src\core, src\world, src\sim, src\ecs,
rem src\game, tests, tools and data\*.csv. The full tree (tools\win\build.bat)
rem is still required once per batch before a push.
rem
rem   tools\win\build-core.bat                  configure + build + gates (Release)
rem   tools\win\build-core.bat Release notest   skip ctest
rem   tools\win\build-core.bat Release fresh    wipe the build dir first
rem
rem The subroutines below are copied from tools\win\build.bat on purpose: this
rem file must not be able to break the full build script.
rem ---------------------------------------------------------------------------

set "PF86=%ProgramFiles(x86)%"
set "PF=%ProgramFiles%"

set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Release"
set "OPT2=%~2"

set "REPO=%~dp0..\.."
pushd "%REPO%" || exit /b 1
set "BUILD=%CD%\build-core-win"

call :find_msvc  || goto :fail
call :find_tool cmake "%PF%\CMake\bin" || goto :fail
call :find_tool ninja ""               || goto :fail

if /i "%OPT2%"=="fresh" if exist "%BUILD%" rmdir /s /q "%BUILD%"

echo [giga-core] Configuring %CONFIG% -^> %BUILD%
cmake -S . -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% -DGIGA_CORE_ONLY=ON || (
    echo [giga-core] CONFIGURE FAILED & goto :fail
)

echo [giga-core] Building
cmake --build "%BUILD%" --parallel || (
    echo [giga-core] BUILD FAILED & goto :fail
)

if /i "%OPT2%"=="notest" goto :done
echo [giga-core] Gates
ctest --test-dir "%BUILD%" -j4 --output-on-failure --no-tests=error || (
    echo [giga-core] GATES FAILED & goto :fail
)

:done
echo [giga-core] OK - %BUILD%\giga_headless.exe FLOOR TICKS SEED
popd & endlocal & exit /b 0

:fail
popd & endlocal & exit /b 1


rem ===========================================================================
rem Subroutines, copied from tools\win\build.bat.
rem ===========================================================================

:find_msvc
if defined VCINSTALLDIR exit /b 0
set "VSWHERE=%PF86%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" echo [giga] ERROR: vswhere.exe not found. Install Visual Studio Build Tools. & exit /b 1
set "VSPATH="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH echo [giga] ERROR: no VS install carries the C++ x64 toolset. Add workload Microsoft.VisualStudio.Workload.VCTools. & exit /b 1
if not exist "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" echo [giga] ERROR: vcvars64.bat missing under %VSPATH% & exit /b 1
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
rem Probe for cl.exe rather than trusting the exit code. vcvars64.bat reports
rem success while producing an unusable environment when the Windows SDK is
rem absent -- the workload can be installed without it. Verify, don't trust.
where cl >nul 2>&1
if errorlevel 1 echo [giga] ERROR: vcvars64 ran but cl.exe is not on PATH. The Windows SDK is probably missing: winget install Microsoft.WindowsSDK.10.0.26100 & exit /b 1
echo [giga] MSVC: %VSPATH%
exit /b 0

rem :find_tool <exe-name> <extra-dir-to-try>
rem Adds the tool's directory to PATH if it is not already resolvable. Searches
rem the caller-supplied hint first, then the WinGet package tree, because a
rem freshly-installed tool is not on the PATH of an already-running shell.
:find_tool
where %1 >nul 2>&1 && exit /b 0
if not "%~2"=="" if exist "%~2\%1.exe" set "PATH=%~2;%PATH%" & echo [giga] %1: %~2 & exit /b 0
set "FOUND="
for /f "delims=" %%n in ('dir /b /s "%LOCALAPPDATA%\Microsoft\WinGet\Packages\%1.exe" 2^>nul') do if not defined FOUND set "FOUND=%%~dpn"
if defined FOUND set "PATH=%FOUND%;%PATH%" & echo [giga] %1: %FOUND% & exit /b 0
echo [giga] ERROR: %1 not found on PATH. Install it (winget) and re-run.
exit /b 1
