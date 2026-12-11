@echo off
rem Havenby Lantern - open an interactive shell in the QNX VM.
rem Type "exit" to leave. Open it twice to get two panes for the demo.
setlocal
cd /d "%~dp0"
set /p IP=<vm_ip.txt
title QNX 8.0 - lantern (%IP%)
ssh -t -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -m hmac-sha2-256 root@%IP%
pause
