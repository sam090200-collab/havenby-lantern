#!/bin/bash
# Run from inside vmw/. Ask VMware for an Intel HD Audio sound card, which is
# what the QNX Sound driver sndrv-ctrl-intel_hda.so drives.
f=local/vmware_files/vmware.vmx
if [ -f "$f" ]; then
  if grep -q '^sound.virtualDev' "$f"; then
    sed -i -e 's/^sound.virtualDev = .*/sound.virtualDev = "hdaudio"/' "$f"
  else
    echo 'sound.virtualDev = "hdaudio"' >> "$f"
  fi
  grep -n '^sound\.' "$f"
else
  echo "no $f yet"
fi
