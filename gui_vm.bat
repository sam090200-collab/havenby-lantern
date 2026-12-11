@echo off
rem Havenby Lantern - graphical UI on a QNX 8.0 VMware VM, from nothing:
rem build, make the VM image (with graphics, and with QNX Sound if those
rem packages are installed in the SDP), start it WITH its window, start the
rem servers and lantern_gui. Results: gui.log, gui_out.log.
rem Takes a few minutes. For later changes use gui_push.bat (much faster).
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"

call build.bat
findstr /c:"RESULT=OK" build.log > nul
if errorlevel 1 (
  echo === gui_vm %DATE% %TIME% > gui.log
  echo build failed - see build.log >> gui.log
  echo RESULT=BUILD_FAILED >> gui.log
  exit /b 1
)

call "%QNX_SDP%\qnxsdp-env.bat" > nul
set "PATH=%PATH%;C:\Program Files (x86)\VMware\VMware Workstation;C:\Program Files\VMware\VMware Workstation"
set MKQNXIMAGE_NO_COLOR=1
set "ROOT=%CD:\=/%"
set "QT=%QNX_TARGET:\=/%"

echo === gui_vm %DATE% %TIME% > gui.log
set SOUND=1
if not exist "%QNX_TARGET%\x86_64\sbin\io-snd" set SOUND=0
echo QNX Sound packages present: %SOUND% >> gui.log

cd vmw
echo --- stop the running VM >> ..\gui.log
call mkqnximage --stop >> ..\gui.log 2>&1
cd ..
ping -n 6 127.0.0.1 > nul

set "DF=vmw\local\snippets\data_files.custom"
> %DF% echo [uid=0 gid=0 perms=755] lantern/bin/lantern_watch=%ROOT%/build/lantern_watch
>> %DF% echo [uid=0 gid=0 perms=755] lantern/bin/lantern_alertd=%ROOT%/build/lantern_alertd
>> %DF% echo [uid=0 gid=0 perms=755] lantern/bin/lantern_scored=%ROOT%/build/lantern_scored
>> %DF% echo [uid=0 gid=0 perms=755] lantern/bin/lantern_ui=%ROOT%/build/lantern_ui
>> %DF% echo [uid=0 gid=0 perms=755] lantern/bin/lantern_latbench=%ROOT%/build/lantern_latbench
>> %DF% echo [uid=0 gid=0 perms=755] lantern/bin/lantern_gui=%ROOT%/build/lantern_gui
>> %DF% echo [uid=0 gid=0 perms=755] lantern/bin/lantern_carer=%ROOT%/build/lantern_carer
>> %DF% echo [uid=0 gid=0 perms=644] lantern/bin/snd_up.sh=%ROOT%/snd_up.sh
for %%f in (gui\assets\*.lfn gui\assets\*.lim) do >> %DF% echo [uid=0 gid=0 perms=644] lantern/assets/%%~nxf=%ROOT%/gui/assets/%%~nxf
if "%SOUND%"=="0" goto nosound
>> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/io-snd=%QT%/x86_64/sbin/io-snd
for %%f in (aplay amixer snd_info wave arecord waverec) do >> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/%%f=%QT%/x86_64/usr/bin/%%f
>> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/libasound.so.5=%QT%/x86_64/lib/libasound.so.5
rem io-snd opens the PCI library as "libpci.so"; the image only has libpci.so.3.0
>> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/libpci.so=%QT%/x86_64/lib/libpci.so
for %%f in (sndrv-ctrl-intel_hda.so sndrv-mixer-hda.so snd-swmix.so snd-splitter.so snd-restore.so) do >> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/%%f=%QT%/x86_64/lib/dll/%%f
>> %DF% echo [uid=0 gid=0 perms=644] lantern/snd/io_snd_hda.conf=%QT%/etc/system/config/sound/io_snd_hda.conf
>> %DF% echo [uid=0 gid=0 perms=644] lantern/snd/snd_test.wav=%ROOT%/snd_test.wav
:nosound

cd vmw
echo --- build image >> ..\gui.log
call mkqnximage --type=vmware --graphics=yes --hostname=lantern-gfx --force --noprompt --ssh-ident=%ROOT%/vmkey/id_ed25519.pub --build >> ..\gui.log 2>&1
echo build exit code %errorlevel% >> ..\gui.log
echo --- vmx fixes >> ..\gui.log
bash ../vm_gfx_fix.sh >> ..\gui.log 2>&1
if "%SOUND%"=="1" bash ../vm_snd_fix.sh >> ..\gui.log 2>&1
echo --- run >> ..\gui.log
call mkqnximage --run >> ..\gui.log 2>&1
echo run exit code %errorlevel% >> ..\gui.log
cd ..

echo --- waiting for the VM to answer >> gui.log
set TRIES=0
:waitip
cd vmw
call mkqnximage --getip > ..\vmw_ip.txt 2>> ..\gui.log
cd ..
set IP=
set /p IP=<vmw_ip.txt
if not "%IP%"=="" goto gotip
set /a TRIES+=1
if %TRIES% GEQ 30 goto noip
ping -n 9 127.0.0.1 > nul
goto waitip

:noip
echo RESULT=NOIP >> gui.log
exit /b 1

:gotip
echo address %IP% after %TRIES% waits >> gui.log
set "SSH=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -m hmac-sha2-256 root@%IP%"
set TRIES=0
:tryssh
%SSH% "sh -s" < vm_cmd_gui.sh > gui_out.log 2>&1
if not errorlevel 1 goto done
set /a TRIES+=1
echo ssh attempt %TRIES% failed >> gui.log
if %TRIES% GEQ 6 goto sshfail
ping -n 9 127.0.0.1 > nul
goto tryssh

:sshfail
echo RESULT=SSH_FAILED >> gui.log
exit /b 1

:done
echo RESULT=DONE >> gui.log
