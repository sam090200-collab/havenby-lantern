@echo off
rem Havenby Lantern - second ssh session: run vm_cmd2.sh, save to vm_out2.log.
setlocal
cd /d "%~dp0"
set /p IP=<vm_ip.txt
echo === vm_exec2 %DATE% %TIME% target %IP% > vm_out2.log
ping -n 2 %IP% >> vm_out2.log 2>&1
"C:\Program Files\Oracle\VirtualBox\VBoxManage.exe" showvminfo lantern --machinereadable | findstr /i "VMState" >> vm_out2.log 2>&1
ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=15 -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -m hmac-sha2-256 root@%IP% "sh -s" < vm_cmd2.sh >> vm_out2.log 2>&1
echo === exit code %errorlevel% >> vm_out2.log
echo RESULT=DONE >> vm_out2.log
