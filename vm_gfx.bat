@echo off
rem Havenby Lantern - graphics gate: build a QNX 8.0 VMware VM with graphics,
rem start it WITH its window, then try to draw. Results: gfx.log, gfx_out.log.
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"
call "%QNX_SDP%\qnxsdp-env.bat" > nul
set "PATH=%PATH%;C:\Program Files (x86)\VMware\VMware Workstation;C:\Program Files\VMware\VMware Workstation;C:\Program Files\Oracle\VirtualBox"
set MKQNXIMAGE_NO_COLOR=1
set "ROOT=%CD:\=/%"

echo === vm_gfx %DATE% %TIME% > gfx.log
where vmrun >> gfx.log 2>&1
if errorlevel 1 (
  echo vmrun.exe not found - is VMware Workstation Pro installed in its default folder? >> gfx.log
  echo RESULT=FAILED >> gfx.log
  exit /b 1
)
rem Free memory: stop the VirtualBox test VM if it is running.
VBoxManage controlvm lantern poweroff >> gfx.log 2>&1

if not exist vmw\local\snippets mkdir vmw\local\snippets
> vmw\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_watch=%ROOT%/build/lantern_watch
>> vmw\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_alertd=%ROOT%/build/lantern_alertd
>> vmw\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_scored=%ROOT%/build/lantern_scored
>> vmw\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_ui=%ROOT%/build/lantern_ui
>> vmw\local\snippets\data_files.custom echo [uid=0 gid=0 perms=755] lantern/bin/lantern_latbench=%ROOT%/build/lantern_latbench

cd vmw
echo --- build >> ..\gfx.log
call mkqnximage --type=vmware --graphics=yes --hostname=lantern-gfx --force --noprompt --ssh-ident=%ROOT%/vmkey/id_ed25519.pub --build >> ..\gfx.log 2>&1
echo build exit code %errorlevel% >> ..\gfx.log
echo --- vmx fix >> ..\gfx.log
bash ../vm_gfx_fix.sh >> ..\gfx.log 2>&1
echo --- run >> ..\gfx.log
call mkqnximage --run >> ..\gfx.log 2>&1
echo run exit code %errorlevel% >> ..\gfx.log
if exist output\vmware.log type output\vmware.log >> ..\gfx.log
echo --- getip >> ..\gfx.log
call mkqnximage --getip > ..\vmw_ip.txt 2>> ..\gfx.log
cd ..
set IP=
set /p IP=<vmw_ip.txt
echo address %IP% >> gfx.log
if "%IP%"=="" (
  echo RESULT=NOIP >> gfx.log
  exit /b 1
)
ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -m hmac-sha2-256 root@%IP% "sh -s" < vm_cmd_gfx.sh > gfx_out.log 2>&1
echo ssh exit code %errorlevel% >> gfx.log
echo RESULT=DONE >> gfx.log
