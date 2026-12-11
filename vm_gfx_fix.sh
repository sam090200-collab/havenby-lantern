#!/bin/bash
# Run from inside vmw/. VMware cannot offer nested virtualisation while it
# runs on top of Hyper-V, and the mkqnximage template asks for it
# (vhv.enable = "TRUE"), which stops the VM from powering on. Turn it off.
f=local/vmware_files/vmware.vmx
if [ -f "$f" ]; then
  sed -i -e 's/^vhv.enable = .*/vhv.enable = "FALSE"/' "$f"
  grep -n '^vhv.enable' "$f"
else
  echo "no $f yet"
fi
