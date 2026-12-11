# Sound gate: can QNX 8.0 in this VM make a sound? (QNX Sound, experimental)
pid_of() { pidin -F "%a %n" 2>/dev/null | grep "$1" | awk '{print $1}' | head -1; }
S=/data/lantern/snd
export LD_LIBRARY_PATH=$S:$LD_LIBRARY_PATH
echo "### system"; uname -a
echo "### pci: multimedia devices (class 04)"; pci-tool -v 2>&1 | grep -B1 -A2 "reg: 04/" | head -20

# io-snd opens the PCI library by the name "libpci.so". The image only has
# libpci.so.3.0, so give it that same file under the name it asks for.
# The PCI hardware module in turn needs the library's symbols to be visible
# to everyone, which a library opened that way is not; preloading it is.
PCILIB=$(ls /proc/boot/libpci.so.3.0 /system/lib/libpci.so.3.0 /lib/libpci.so.3.0 2>/dev/null | head -1)
echo "### pci library: $PCILIB"
rm -f $S/libpci.so
ln -s $PCILIB $S/libpci.so
ls -l $S/libpci.so

start_snd() {
  P=$(pid_of io-snd); [ -n "$P" ] && kill $P && sleep 1
  "$@" > /data/lantern/io-snd.log 2>&1 &
  sleep 4
  echo "--- io-snd output"; cat /data/lantern/io-snd.log
  ls /dev/snd > /dev/null 2>&1
}

echo "### attempt A: preload the PCI library"
if start_snd env LD_PRELOAD=$PCILIB $S/io-snd -c $S/io_snd_hda.conf; then
  echo "A: /dev/snd is there"
else
  echo "A: no /dev/snd"
  echo "### attempt B: the same, with the PCI server's environment"
  if start_snd env LD_PRELOAD=$PCILIB PCI_HW_MODULE=pci_hw-Intel_x86.so \
       PCI_DEBUG_MODULE=pci_debug2.so PCI_SLOG_MODULE=pci_slog2.so \
       PCI_BKWD_COMPAT_MODULE=/proc/boot/pci_bkwd_compat.so PCI_CAP_MODULE_DIR=/proc/boot \
       PCI_HW_CONFIG_FILE=/proc/boot/pci_hw.cfg $S/io-snd -c $S/io_snd_hda.conf; then
    echo "B: /dev/snd is there"
  else
    echo "B: no /dev/snd"
  fi
fi
pidin -F "%a %b %N" | grep io-snd | head -3
echo "### /dev/snd"; ls -l /dev/snd 2>&1
echo "### snd_info"; $S/snd_info 2>&1 | head -40
echo "### slog (last io-snd lines, settings left out)"
slog2info 2>/dev/null | grep -i "io_snd" | grep -v "'" | grep -v "\[ctrl\]" | tail -45 | cut -c52-
echo "### mixer"; $S/amixer 2>&1 | head -70
# each player gets six seconds, so a stuck device cannot hold this script up
echo "### play (aplay)"
$S/aplay -v $S/snd_test.wav > /data/lantern/aplay.log 2>&1 &
AP=$!; sleep 6; kill $AP 2>/dev/null && echo "(aplay was still running after 6 s; stopped)"
head -30 /data/lantern/aplay.log
echo "### play (wave)"
$S/wave $S/snd_test.wav > /data/lantern/wave.log 2>&1 &
AP=$!; sleep 6; kill $AP 2>/dev/null && echo "(wave was still running after 6 s; stopped)"
head -20 /data/lantern/wave.log
echo "### end"
