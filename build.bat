@echo off
rem Havenby Lantern - build for QNX 8.0 on a Windows host.
rem Double-click, or run from cmd. Output goes to build\ and build.log.
rem Set QNX_SDP first if the SDP is not in D:\QNX\QNX800.
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"

if not exist "%QNX_SDP%\qnxsdp-env.bat" (
  echo qnxsdp-env.bat not found in %QNX_SDP% > build.log
  type build.log
  pause
  exit /b 1
)
call "%QNX_SDP%\qnxsdp-env.bat" > nul

if not exist build mkdir build
set "QCC=qcc -Vgcc_ntox86_64 -std=gnu11 -O2 -g -Wall -Wextra -Iinclude"
set FAILED=0

echo === Havenby Lantern build %DATE% %TIME% > build.log
echo QNX_HOST=%QNX_HOST% >> build.log
echo QNX_TARGET=%QNX_TARGET% >> build.log

echo --- lantern_alertd >> build.log
%QCC% -o build\lantern_alertd src\alertd.c src\rules.c src\journal.c >> build.log 2>&1
if errorlevel 1 set FAILED=1

echo --- lantern_scored >> build.log
%QCC% -o build\lantern_scored src\scored.c src\rules.c src\journal.c src\state.c >> build.log 2>&1
if errorlevel 1 set FAILED=1

echo --- lantern_watch >> build.log
%QCC% -o build\lantern_watch src\watch.c >> build.log 2>&1
if errorlevel 1 set FAILED=1

echo --- lantern_ui >> build.log
%QCC% -o build\lantern_ui src\ui.c src\rules.c >> build.log 2>&1
if errorlevel 1 set FAILED=1

echo --- lantern_latbench >> build.log
%QCC% -o build\lantern_latbench src\latbench.c >> build.log 2>&1
if errorlevel 1 set FAILED=1

echo --- lantern_carer >> build.log
%QCC% -Igui -o build\lantern_carer src\carer.c src\rules.c gui\synth.c gui\sound_qnx.c -lm >> build.log 2>&1
if errorlevel 1 set FAILED=1

rem The graphical UI needs the Screen library (QNX Software Center:
rem "Screen" packages). zlib is linked in so the target needs no extra file.
echo --- lantern_gui >> build.log
%QCC% -Igui -o build\lantern_gui gui\main_qnx.c gui\autopilot.c gui\app.c gui\idle.c gui\yarn.c gui\synth.c gui\sound_qnx.c gui\scene.c gui\gfx.c gui\backend_qnx.c src\rules.c -lscreen -Wl,-Bstatic -lz -Wl,-Bdynamic -lm >> build.log 2>&1
if errorlevel 1 set FAILED=1

if "%FAILED%"=="0" (echo RESULT=OK >> build.log) else (echo RESULT=FAILED >> build.log)
rem (build.log holds the output)
