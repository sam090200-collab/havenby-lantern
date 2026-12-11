@echo off
rem Havenby Lantern - rebuild the QNX VM and start it WITH its window, so
rem the boot can be seen and recorded. Then record its address.
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"
call "%QNX_SDP%\qnxsdp-env.bat" > nul
set "PATH=%PATH%;C:\Program Files\Oracle\VirtualBox"
set MKQNXIMAGE_NO_COLOR=1
set "ROOT=%CD:\=/%"
echo === vm_show %DATE% %TIME% > vm.log
cd vm
call mkqnximage --type=vbox --hostname=lantern --force --noprompt --ssh-ident=%ROOT%/vmkey/id_ed25519.pub --build --run >> ..\vm.log 2>&1
call mkqnximage --getip > ..\vm_ip.txt 2>> ..\vm.log
type ..\vm_ip.txt >> ..\vm.log
echo RESULT=DONE >> ..\vm.log
