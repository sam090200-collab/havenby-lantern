@echo off
rem Havenby Lantern - graphics gate, part 2: find the running VMware VM,
rem then try to draw in it. Results: gfx.log, gfx_out.log.
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"
call "%QNX_SDP%\qnxsdp-env.bat" > nul
set "PATH=%PATH%;C:\Program Files (x86)\VMware\VMware Workstation;C:\Program Files\VMware\VMware Workstation"
set MKQNXIMAGE_NO_COLOR=1
echo === vm_gfx_try %DATE% %TIME% >> gfx.log
arp -a | findstr /i "00-0c-29 00-50-56" >> gfx.log 2>&1
cd vmw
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
