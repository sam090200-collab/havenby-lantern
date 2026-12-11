@echo off
rem Havenby Lantern - run the latency test (vm_cmd_lat.sh) inside the QNX VM over
rem ssh and save everything they print to vm_out_lat.log.
setlocal
cd /d "%~dp0"
set /p IP=<vm_ip.txt
echo === vm_lat %DATE% %TIME% target %IP% > vm_out_lat.log
ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=10 -m hmac-sha2-256 root@%IP% "sh -s" < vm_cmd_lat.sh >> vm_out_lat.log 2>&1
echo === exit code %errorlevel% >> vm_out_lat.log
echo RESULT=DONE >> vm_out_lat.log
