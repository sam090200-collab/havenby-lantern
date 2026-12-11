@echo off
rem Havenby Lantern - run the commands in vm_cmd.sh inside the QNX VM over
rem ssh and save everything they print to vm_out.log.
setlocal
cd /d "%~dp0"
set /p IP=<vm_ip.txt
echo === vm_exec %DATE% %TIME% target %IP% > vm_out.log
ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=10 -m hmac-sha2-256 root@%IP% "sh -s" < vm_cmd.sh >> vm_out.log 2>&1
echo === exit code %errorlevel% >> vm_out.log
echo RESULT=DONE >> vm_out.log
