@echo off
rem Havenby Lantern - sound gate, quick retry in the VMware VM that is
rem already running: run vm_cmd_snd.sh again. Results: snd_out.log.
setlocal
cd /d "%~dp0"
set IP=
set /p IP=<vmw_ip.txt
echo === snd_try %DATE% %TIME% target %IP% >> snd.log
if "%IP%"=="" (
  echo no address in vmw_ip.txt >> snd.log
  exit /b 1
)
ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=20 -m hmac-sha2-256 root@%IP% "sh -s" < vm_cmd_snd.sh > snd_out.log 2>&1
echo ssh exit code %errorlevel% >> snd.log
echo RESULT=DONE >> snd.log
