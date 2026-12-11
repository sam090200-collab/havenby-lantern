@echo off
rem Havenby Lantern - break things on purpose while the graphical UI is on
rem screen, to see (and film) the system put itself right.
setlocal
cd /d "%~dp0"
set IP=
set /p IP=<vmw_ip.txt
if "%IP%"=="" (
  echo No address in vmw_ip.txt - start the VM with gui_vm.bat first.
  pause
  exit /b 1
)
set "SSH=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -o LogLevel=ERROR -m hmac-sha2-256 root@%IP%"
:menu
echo.
echo   Havenby Lantern - break something, then watch the screen
echo.
echo     1  kill the scoring server      (it dies at once)
echo     2  freeze the scoring server    (it hangs; the watchman must notice)
echo     3  kill the alert server
echo     4  freeze the alert server      (then send a high result from the UI)
echo     5  show the watchman's log
echo     6  seed two low days            (a third low day then brings the gentle note)
echo     Q  quit
echo.
choice /c 123456Q /n /m "  > "
if errorlevel 7 exit /b 0
set N=%errorlevel%
%SSH% "sh -s %N%" < vm_cmd_demo.sh
echo %DATE% %TIME% action %N% exit code %errorlevel% >> demo.log
goto menu
