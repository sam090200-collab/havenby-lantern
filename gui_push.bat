@echo off
rem Havenby Lantern - quick update of the graphical UI in the VMware VM that
rem is already running: build, copy the programs and the UI's assets over
rem ssh, restart everything. Results: gui.log, gui_out.log.
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"

call build.bat
findstr /c:"RESULT=OK" build.log > nul
if errorlevel 1 (
  echo === gui_push %DATE% %TIME% > gui.log
  echo build failed - see build.log >> gui.log
  echo RESULT=BUILD_FAILED >> gui.log
  exit /b 1
)

call "%QNX_SDP%\qnxsdp-env.bat" > nul
set "PATH=%PATH%;C:\Program Files (x86)\VMware\VMware Workstation;C:\Program Files\VMware\VMware Workstation"
set MKQNXIMAGE_NO_COLOR=1
echo === gui_push %DATE% %TIME% > gui.log
cd vmw
call mkqnximage --getip > ..\vmw_ip.txt 2>> ..\gui.log
cd ..
set IP=
set /p IP=<vmw_ip.txt
echo address %IP% >> gui.log
if "%IP%"=="" (
  echo The VM does not answer. Start it with gui_vm.bat first. >> gui.log
  echo RESULT=NOIP >> gui.log
  exit /b 1
)
set "SSH=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -m hmac-sha2-256 root@%IP%"

%SSH% "mkdir -p /data/lantern/assets /data/lantern/bin" >> gui.log 2>&1
if errorlevel 1 (
  echo RESULT=SSH_FAILED >> gui.log
  exit /b 1
)
for %%f in (gui\assets\*.lfn gui\assets\*.lim) do %SSH% "cat > /data/lantern/assets/%%~nxf" < %%f >> gui.log 2>&1
rem every program goes over as <name>.new; vm_cmd_gui.sh swaps them in
for %%p in (lantern_watch lantern_alertd lantern_scored lantern_ui lantern_latbench lantern_carer lantern_gui) do %SSH% "cat > /data/lantern/bin/%%p.new && chmod 755 /data/lantern/bin/%%p.new" < build\%%p >> gui.log 2>&1
%SSH% "cat > /data/lantern/bin/snd_up.sh" < snd_up.sh >> gui.log 2>&1
echo copy exit code %errorlevel% >> gui.log
%SSH% "sh -s" < vm_cmd_gui.sh > gui_out.log 2>&1
echo ssh exit code %errorlevel% >> gui.log
echo RESULT=DONE >> gui.log
