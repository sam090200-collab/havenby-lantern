@echo off
rem Havenby Lantern - one click: compile, rebuild and restart the QNX VM,
rem then run the functional test inside it. Results: build.log, vm.log,
rem vm_out.log. Progress is written to go.log.
setlocal
cd /d "%~dp0"
echo === go %DATE% %TIME% > go.log

echo step 1 of 3: compile
call build.bat
findstr /c:"RESULT=OK" build.log > nul
if errorlevel 1 (
  echo build failed, see build.log >> go.log
  echo RESULT=FAILED >> go.log
  exit /b 1
)
echo build ok %TIME% >> go.log

echo step 2 of 3: rebuild and start the QNX VM (1 to 3 minutes)
call vm_make.bat
set IP=
set /p IP=<vm_ip.txt
if "%IP%"=="" (
  echo VM did not report an address, see vm.log >> go.log
  echo RESULT=FAILED >> go.log
  exit /b 1
)
echo vm up at %IP% %TIME% >> go.log

echo step 3 of 3: run the functional test in QNX
call vm_exec.bat
echo test finished %TIME% >> go.log
echo RESULT=DONE >> go.log
