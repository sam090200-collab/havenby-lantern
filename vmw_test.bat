@echo off
rem Havenby Lantern - the functional run (vm_cmd.sh: happy path, crash, hang,
rem export) on the VMware VM that is already running, then the graphical UI
rem is started again. Results: vm_out_vmw.log.
setlocal
cd /d "%~dp0"
set IP=
set /p IP=<vmw_ip.txt
echo === vmw_test %DATE% %TIME% target %IP% > vm_out_vmw.log
if "%IP%"=="" (
  echo no address in vmw_ip.txt - start the VM with gui_vm.bat first >> vm_out_vmw.log
  echo RESULT=NOIP >> vm_out_vmw.log
  exit /b 1
)
set "SSH=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -m hmac-sha2-256 root@%IP%"
%SSH% "sh -s" < vm_cmd.sh >> vm_out_vmw.log 2>&1
echo === test exit code %errorlevel% >> vm_out_vmw.log
echo === the caregiver's end >> vm_out_vmw.log
%SSH% "sh -s" < vm_cmd_carer.sh >> vm_out_vmw.log 2>&1
echo === carer test exit code %errorlevel% >> vm_out_vmw.log
echo === starting the servers and the graphical UI again >> vm_out_vmw.log
%SSH% "sh -s" < vm_cmd_gui.sh >> vm_out_vmw.log 2>&1
echo === exit code %errorlevel% >> vm_out_vmw.log
echo RESULT=DONE >> vm_out_vmw.log
