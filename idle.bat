@echo off
rem Havenby Lantern - the resting light, for filming.
rem Before: run gui_push.bat once so the VM has the newest lantern_gui.
rem The UI restarts, rests after 5 seconds untouched, and then shows each
rem mood of the resting light in turn: Ember, Water, Voyage, Dream
rem (15 seconds each, about one minute for all four). Touch to wake it.
setlocal
cd /d "%~dp0"
title Havenby Lantern - resting light
set IP=
set /p IP=<vmw_ip.txt
if "%IP%"=="" (
  echo No address in vmw_ip.txt - start the VM with gui_vm.bat first.
  pause
  exit /b 1
)
set "SSH=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -o LogLevel=ERROR -m hmac-sha2-256 root@%IP%"
echo === idle %DATE% %TIME% > idle.log
echo.
echo   Start the screen recorder now, then press a key.
echo   Do not touch the mouse in VMware for about 70 seconds.
pause > nul
%SSH% "cat > /data/lantern/bin/snd_up.sh" < snd_up.sh >> idle.log 2>&1
%SSH% "sh -s" < vm_cmd_idle.sh >> idle.log 2>&1
echo.
echo   Resting light starts in about 5 seconds...
timeout /t 75 /nobreak > nul
%SSH% "cat /data/lantern/gui.log" >> idle.log 2>&1
echo RESULT=DONE >> idle.log
echo   Done. You can stop the recording.
pause
