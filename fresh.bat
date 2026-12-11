@echo off
rem Havenby Lantern - before filming: clear the journals in the VMware VM,
rem give the lantern about two weeks of ordinary history, and restart the
rem servers and the graphical UI. Results: fresh.log.
setlocal
cd /d "%~dp0"
set IP=
set /p IP=<vmw_ip.txt
echo === fresh %DATE% %TIME% target %IP% > fresh.log
if "%IP%"=="" (
  echo no address in vmw_ip.txt - start the VM with gui_vm.bat first >> fresh.log
  echo RESULT=NOIP >> fresh.log
  exit /b 1
)
set "SSH=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -o LogLevel=ERROR -m hmac-sha2-256 root@%IP%"
%SSH% "sh -s" < vm_cmd_fresh.sh >> fresh.log 2>&1
%SSH% "sh -s" < vm_cmd_gui.sh >> fresh.log 2>&1
echo RESULT=DONE >> fresh.log
