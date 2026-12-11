@echo off
rem Havenby Lantern - the filmed demo, played by the lantern itself.
rem Before: the VMware VM is running (gui_vm.bat) and carer.bat is open.
rem It resets the lantern, shows that this is QNX 8.0, waits for you to
rem start recording, then plays autopilot.txt (about 3 minutes).
setlocal
cd /d "%~dp0"
title Havenby Lantern - autoplay
set IP=
set /p IP=<vmw_ip.txt
if "%IP%"=="" (
  echo No address in vmw_ip.txt - start the VM with gui_vm.bat first.
  pause
  exit /b 1
)
set "SSH=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -o LogLevel=ERROR -m hmac-sha2-256 root@%IP%"
echo === autoplay %DATE% %TIME% > autoplay.log

echo Getting the lantern ready...
%SSH% "cat > /data/lantern/autopilot.txt" < autopilot.txt >> autoplay.log 2>&1
%SSH% "cat > /data/lantern/bin/fault.sh" < fault.sh >> autoplay.log 2>&1
%SSH% "cat > /data/lantern/bin/snd_up.sh" < snd_up.sh >> autoplay.log 2>&1
%SSH% "sh -s" < vm_cmd_fresh.sh >> autoplay.log 2>&1
cls
echo.
echo   $ uname -a
%SSH% "uname -a"
echo.
echo   $ pidin ^| grep lantern
%SSH% "pidin -F '%%a %%b %%N' | grep -e lantern -e io-snd"
echo.
echo   ------------------------------------------------------------------
echo   Start the screen recorder now (with system sound), then press a key.
echo   The demo takes about 3 minutes. Do not touch the mouse in VMware.
echo   ------------------------------------------------------------------
pause > nul
%SSH% "sh -s" < vm_cmd_autoplay.sh >> autoplay.log 2>&1
echo.
echo   Playing...
timeout /t 182 /nobreak > nul
%SSH% "cat /data/lantern/gui.log" >> autoplay.log 2>&1
echo RESULT=DONE >> autoplay.log
echo.
echo   Done. Stop the recorder. (The times of each shot are in autoplay.log.)
pause
