@echo off
rem Havenby Lantern - build a QNX 8.0 VirtualBox VM that contains the
rem programs, start it headless and record its IP address.
rem Needs: build.bat run first, VirtualBox installed, Windows OpenSSH client.
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"
call "%QNX_SDP%\qnxsdp-env.bat" > nul
set "PATH=%PATH%;C:\Program Files\Oracle\VirtualBox"
set MKQNXIMAGE_NO_COLOR=1
set "ROOT=%CD:\=/%"

echo === vm_make %DATE% %TIME% > vm.log
if not exist build\lantern_watch (
  echo build\lantern_watch not found - run build.bat first >> vm.log
  echo RESULT=FAILED >> vm.log
  exit /b 1
)

rem A key pair used only to log in to this local test VM.
if not exist vmkey mkdir vmkey
if not exist vmkey\id_ed25519 ssh-keygen -q -t ed25519 -N "" -C lantern-vm -f vmkey\id_ed25519 >> vm.log 2>&1

rem Put the programs on the VM's data partition (mounted at /data).
if not exist vm\local\snippets mkdir vm\local\snippets
> vm\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_watch=%ROOT%/build/lantern_watch
>> vm\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_alertd=%ROOT%/build/lantern_alertd
>> vm\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_scored=%ROOT%/build/lantern_scored
>> vm\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_ui=%ROOT%/build/lantern_ui
>> vm\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_latbench=%ROOT%/build/lantern_latbench

cd vm
echo --- mkqnximage build and run >> ..\vm.log
call mkqnximage --type=vbox --hostname=lantern --force --noprompt --ssh-ident=%ROOT%/vmkey/id_ed25519.pub --build --run=-h >> ..\vm.log 2>&1
echo mkqnximage exit code %errorlevel% >> ..\vm.log
echo --- getip >> ..\vm.log
call mkqnximage --getip > ..\vm_ip.txt 2>> ..\vm.log
type ..\vm_ip.txt >> ..\vm.log
if exist output\vbox.log type output\vbox.log >> ..\vm.log
echo RESULT=DONE >> ..\vm.log
