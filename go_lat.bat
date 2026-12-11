@echo off
rem Havenby Lantern - one click: compile, rebuild and restart the QNX VM,
rem then run the latency test. Run this on an otherwise idle host.
setlocal
cd /d "%~dp0"
echo === go_lat %DATE% %TIME% > go.log
echo step 1 of 3: compile
call build.bat
findstr /c:"RESULT=OK" build.log > nul
if errorlevel 1 (
  echo build failed, see build.log >> go.log
  echo RESULT=FAILED >> go.log
  exit /b 1
)
echo build ok %TIME% >> go.log
echo step 2 of 3: rebuild and start the QNX VM
call vm_make.bat
set IP=
set /p IP=<vm_ip.txt
if "%IP%"=="" (
  echo VM did not report an address, see vm.log >> go.log
  echo RESULT=FAILED >> go.log
  exit /b 1
)
echo vm up at %IP% %TIME% >> go.log
echo step 3 of 3: latency test in QNX (about 1.5 minutes)
call vm_lat.bat
echo latency test finished %TIME% >> go.log
echo RESULT=DONE >> go.log
