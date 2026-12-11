@echo off
rem Havenby Lantern - find the VM's current address, then run vm_cmd3.sh
rem inside it and save the output to vm_out3.log. Does not restart the VM.
setlocal
if "%QNX_SDP%"=="" set "QNX_SDP=D:\QNX\QNX800"
cd /d "%~dp0"
call "%QNX_SDP%\qnxsdp-env.bat" > nul
set "PATH=%PATH%;C:\Program Files\Oracle\VirtualBox"
set MKQNXIMAGE_NO_COLOR=1
echo === vm_logs %DATE% %TIME% > vm_out3.log
VBoxManage showvminfo lantern --machinereadable | findstr /i "VMState=" >> vm_out3.log 2>&1
arp -a | findstr /i "52-54-00" >> vm_out3.log 2>&1
cd vm
call mkqnximage --getip > ..\vm_ip.txt 2>> ..\vm_out3.log
cd ..
set /p IP=<vm_ip.txt
echo address %IP% >> vm_out3.log
ping -n 2 %IP% | findstr /i "TTL" >> vm_out3.log 2>&1
ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -m hmac-sha2-256 root@%IP% "sh -s" < vm_cmd3.sh >> vm_out3.log 2>&1
echo === exit code %errorlevel% >> vm_out3.log
echo RESULT=DONE >> vm_out3.log
