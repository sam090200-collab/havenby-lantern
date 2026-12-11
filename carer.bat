@echo off
rem Havenby Lantern - the caregiver station, in this window. It shows the
rem alerts nobody has seen yet and sounds when one arrives. Press Enter to
rem mark the oldest as seen, Q then Enter to leave. Keep it beside the
rem VMware window.
setlocal
cd /d "%~dp0"
set IP=
set /p IP=<vmw_ip.txt
if "%IP%"=="" (
  echo No address in vmw_ip.txt - start the VM with gui_vm.bat first.
  pause
  exit /b 1
)
title Caregiver station - Havenby Lantern
ssh -t -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o ConnectTimeout=20 -o LogLevel=ERROR -m hmac-sha2-256 root@%IP% "TZ=CST-8 LD_LIBRARY_PATH=/data/lantern/snd:$LD_LIBRARY_PATH /data/lantern/bin/lantern_carer"
echo.
echo The station has stopped.
pause
