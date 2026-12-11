@echo off
rem Havenby Lantern - find an ssh cipher that works with the VirtualBox VM.
setlocal
cd /d "%~dp0"
set /p IP=<vm_ip.txt
set "BASE=ssh -i vmkey\id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=NUL -o BatchMode=yes -o ConnectTimeout=10"
echo === vm_diag %DATE% %TIME% target %IP% > vm_diag.log
ssh -V >> vm_diag.log 2>&1
ping -n 2 %IP% >> vm_diag.log 2>&1

echo --- default, verbose >> vm_diag.log
%BASE% -v root@%IP% "uname -a; echo REMOTE_OK" >> vm_diag.log 2>&1

for %%C in (aes128-ctr aes256-ctr aes128-gcm@openssh.com aes256-gcm@openssh.com chacha20-poly1305@openssh.com) do (
  echo --- cipher %%C try 1 >> vm_diag.log
  %BASE% -c %%C root@%IP% "uname -a; echo REMOTE_OK" >> vm_diag.log 2>&1
  echo --- cipher %%C try 2 >> vm_diag.log
  %BASE% -c %%C root@%IP% "ls -l /data/lantern/bin; echo REMOTE_OK" >> vm_diag.log 2>&1
)
for %%M in (hmac-sha2-256 hmac-sha2-512 hmac-sha1) do (
  echo --- aes128-ctr with mac %%M >> vm_diag.log
  %BASE% -c aes128-ctr -m %%M root@%IP% "uname -a; echo REMOTE_OK" >> vm_diag.log 2>&1
)
echo RESULT=DONE >> vm_diag.log
