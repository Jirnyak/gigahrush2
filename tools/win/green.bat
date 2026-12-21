@echo off
rem ---------------------------------------------------------------------------
rem gigahrush2 - full build + ctest, then mark HEAD as green for the pre-push check.
rem
rem Runs the tested tools\win\build.bat unchanged. If it succeeds and ctest was not
rem skipped, tools\green_stamp.py --mark-built records the tree of HEAD; the mark is
rem refused when tracked files differ from HEAD (commit first, then build).
rem
rem   tools\win\green.bat            same arguments as build.bat
rem ---------------------------------------------------------------------------
call "%~dp0build.bat" %*
if errorlevel 1 exit /b 1
if /i "%~2"=="notest" echo [giga] notest: ctest was skipped, no green mark & exit /b 0
python -B "%~dp0..\green_stamp.py" --mark-built
exit /b %errorlevel%
