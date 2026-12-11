@echo off
rem Havenby Lantern - hard-reset the VM, wait for it to boot, then run
rem vm_cmd3.sh inside it and save the output to vm_out3.log.
setlocal
cd /d "%~dp0"
set /p IP=<vm_ip.txt
echo === vm_reset %DATE% %TIME% target %IP% > vm_out3.log
"C:\Program Files\Oracle\VirtualBox\VBoxManage.exe" controlvm lantern reset >> vm_out3.log 2>&1
ping -n 31 127.0.0.1 > nul
ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -m hmac-sha2-256 root@%IP% "sh -s" < vm_cmd3.sh >> vm_out3.log 2>&1
echo === exit code %errorlevel% >> vm_out3.log
echo RESULT=DONE >> vm_out3.log
