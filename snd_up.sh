# QNX Sound (optional): make sure io-snd is running and answering; start or
# restart it if not. Sourced by vm_cmd_gui.sh and vm_cmd_autoplay.sh.
#
# Two things the experimental package needs on this image: the PCI library
# under the name io-snd asks for (libpci.so), and that library preloaded so
# the PCI hardware module can see its symbols, together with the PCI
# settings the system's own PCI server was started with.
S=/data/lantern/snd
snd_answers() {
  # io-snd can stop answering; then even "ls /dev/snd" would wait forever.
  rm -f /tmp/snd_ls
  ( ls /dev/snd > /tmp/snd_ls 2>&1 & )
  sleep 1
  grep -q pcm /tmp/snd_ls 2>/dev/null
}
if [ -x $S/io-snd ]; then
  export LD_LIBRARY_PATH=$S:$LD_LIBRARY_PATH
  if [ -n "$(pid_of io-snd)" ] && ! snd_answers; then
    echo "### QNX Sound is not answering; restarting it"
    kill -9 $(pid_of io-snd)
    sleep 1
  fi
  if [ -z "$(pid_of io-snd)" ]; then
    echo "### starting QNX Sound"
    PCILIB=$(ls /proc/boot/libpci.so.3.0 /system/lib/libpci.so.3.0 /lib/libpci.so.3.0 2>/dev/null | head -1)
    rm -f $S/libpci.so; ln -s $PCILIB $S/libpci.so
    env LD_PRELOAD=$PCILIB PCI_HW_MODULE=pci_hw-Intel_x86.so \
        PCI_DEBUG_MODULE=pci_debug2.so PCI_SLOG_MODULE=pci_slog2.so \
        PCI_BKWD_COMPAT_MODULE=/proc/boot/pci_bkwd_compat.so PCI_CAP_MODULE_DIR=/proc/boot \
        PCI_HW_CONFIG_FILE=/proc/boot/pci_hw.cfg \
        $S/io-snd -c $S/io_snd_hda.conf > /data/lantern/io-snd.log 2>&1 < /dev/null &
    sleep 3
  fi
  if snd_answers; then echo "### QNX Sound answering"; else echo "### QNX Sound NOT answering; the UI will be silent"; fi
else
  echo "### no QNX Sound on this image; the UI will be silent"
fi
