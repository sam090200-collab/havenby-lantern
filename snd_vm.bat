@echo off
rem Havenby Lantern - sound gate. Rebuilds the VMware VM with the QNX Sound
rem packages (experimental) on board and an Intel HD Audio virtual sound
rem card, then tries to play a short chime. Results: snd.log, snd_out.log.
rem Turn the PC speakers on. Takes a few minutes.
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"

call build.bat
findstr /c:"RESULT=OK" build.log > nul
if errorlevel 1 (
  echo === snd_vm %DATE% %TIME% > snd.log
  echo build failed - see build.log >> snd.log
  echo RESULT=BUILD_FAILED >> snd.log
  exit /b 1
)

call "%QNX_SDP%\qnxsdp-env.bat" > nul
set "PATH=%PATH%;C:\Program Files (x86)\VMware\VMware Workstation;C:\Program Files\VMware\VMware Workstation"
set MKQNXIMAGE_NO_COLOR=1
set "ROOT=%CD:\=/%"
set "QT=%QNX_TARGET:\=/%"

echo === snd_vm %DATE% %TIME% > snd.log
if not exist "%QNX_TARGET%\x86_64\sbin\io-snd" (
  echo io-snd not found - install the Sound packages in the QNX Software Center >> snd.log
  echo RESULT=NO_SOUND_PACKAGES >> snd.log
  exit /b 1
)

cd vmw
echo --- stop the running VM >> ..\snd.log
call mkqnximage --stop >> ..\snd.log 2>&1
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
for %%f in (gui\assets\*.lfn gui\assets\*.lim) do >> %DF% echo [uid=0 gid=0 perms=644] lantern/assets/%%~nxf=%ROOT%/gui/assets/%%~nxf
>> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/io-snd=%QT%/x86_64/sbin/io-snd
for %%f in (aplay amixer snd_info wave arecord waverec) do >> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/%%f=%QT%/x86_64/usr/bin/%%f
>> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/libasound.so.5=%QT%/x86_64/lib/libasound.so.5
rem io-snd opens the PCI library as "libpci.so"; the image only has libpci.so.3.0
>> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/libpci.so=%QT%/x86_64/lib/libpci.so
for %%f in (sndrv-ctrl-intel_hda.so sndrv-mixer-hda.so snd-swmix.so snd-splitter.so snd-restore.so) do >> %DF% echo [uid=0 gid=0 perms=755] lantern/snd/%%f=%QT%/x86_64/lib/dll/%%f
>> %DF% echo [uid=0 gid=0 perms=644] lantern/snd/io_snd_hda.conf=%QT%/etc/system/config/sound/io_snd_hda.conf
>> %DF% echo [uid=0 gid=0 perms=644] lantern/snd/snd_test.wav=%ROOT%/snd_test.wav

cd vmw
echo --- build image >> ..\snd.log
call mkqnximage --type=vmware --graphics=yes --hostname=lantern-gfx --force --noprompt --ssh-ident=%ROOT%/vmkey/id_ed25519.pub --build >> ..\snd.log 2>&1
echo build exit code %errorlevel% >> ..\snd.log
echo --- vmx fixes >> ..\snd.log
bash ../vm_gfx_fix.sh >> ..\snd.log 2>&1
bash ../vm_snd_fix.sh >> ..\snd.log 2>&1
echo --- run >> ..\snd.log
call mkqnximage --run >> ..\snd.log 2>&1
echo run exit code %errorlevel% >> ..\snd.log
cd ..

echo --- waiting for the VM to answer >> snd.log
set TRIES=0
:waitip
cd vmw
call mkqnximage --getip > ..\vmw_ip.txt 2>> ..\snd.log
cd ..
set IP=
set /p IP=<vmw_ip.txt
if not "%IP%"=="" goto gotip
set /a TRIES+=1
if %TRIES% GEQ 30 goto noip
ping -n 9 127.0.0.1 > nul
goto waitip

:noip
echo RESULT=NOIP >> snd.log
exit /b 1

:gotip
echo address %IP% after %TRIES% waits >> snd.log
set "SSH=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -m hmac-sha2-256 root@%IP%"
set TRIES=0
:tryssh
%SSH% "sh -s" < vm_cmd_snd.sh > snd_out.log 2>&1
if not errorlevel 1 goto started
set /a TRIES+=1
echo ssh attempt %TRIES% failed >> snd.log
if %TRIES% GEQ 6 goto sshfail
ping -n 9 127.0.0.1 > nul
goto tryssh

:sshfail
echo RESULT=SSH_FAILED >> snd.log
exit /b 1

:started
echo --- start the graphical UI >> snd.log
%SSH% "sh -s" < vm_cmd_gui.sh > gui_out.log 2>&1
echo RESULT=DONE >> snd.log
