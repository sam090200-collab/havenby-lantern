@echo off
rem Havenby Lantern - a shell on the QNX VMware VM, in this window.
rem Type exit to leave.
setlocal
cd /d "%~dp0"
set IP=
set /p IP=<vmw_ip.txt
if "%IP%"=="" (
  echo No address in vmw_ip.txt - start the VM with gui_vm.bat first.
  pause
  exit /b 1
)
title QNX 8.0 - Havenby Lantern
ssh -t -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o ConnectTimeout=20 -o LogLevel=ERROR -m hmac-sha2-256 root@%IP%
