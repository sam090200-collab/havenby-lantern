# Getting a sound out of QNX 8.0 in a VMware virtual machine

QNX SDP 8.0 did not ship with audio at first. There is now a set of packages called **QNX Sound** in the QNX Software Center, marked *Experimental*. This is a record of getting it to play on a `mkqnximage` VMware target: what was installed, the two things that went wrong, what fixed each, and how a C program then plays sound without depending on the packages at build time.

Everything here was done once, on one machine, on 10 December 2026: QNX SDP 8.0.6, QNX Sound build 247 (20 June 2025), VMware Workstation Pro 26H1 on a Windows host. Where something was not tested, it says so.

## What you install

In the QNX Software Center, under *QNX Software Development Platform → Sound*, there were four packages. Installing the group put these files into the SDP's target tree (x86_64):

| File | What it is |
|---|---|
| `sbin/io-snd` | the sound manager (the role `io-audio` had in QNX 7) |
| `lib/dll/sndrv-ctrl-intel_hda.so`, `sndrv-mixer-hda.so` | Intel HD Audio controller driver and its mixer |
| `lib/dll/snd-swmix.so`, `snd-splitter.so`, `snd-restore.so` | software mixer, input splitter, settings restore |
| `lib/dll/sndrv-ctrl-usb.so` | USB audio class driver (not used here) |
| `lib/libasound.so.5` | the client library, with an ALSA-style API |
| `usr/bin/aplay`, `arecord`, `amixer`, `snd_info`, `wave`, `waverec` | utilities |
| `etc/system/config/sound/io_snd_hda.conf` | a sample configuration for the HDA driver |
| `usr/include/alsa/*.h` | headers |

`strings` on the HDA driver shows the text `HDA Intel VMWare`, and its log shows it probing for PCI id `15ad:1977`, which is VMware's HD Audio controller. That is what made this worth trying.

## Step 1 — ask VMware for an HD Audio card

`mkqnximage --type=vmware` writes `local/vmware_files/vmware.vmx` with `sound.present = "TRUE"` but no device type. We added one line:

```
sound.virtualDev = "hdaudio"
```

(`vm_snd_fix.sh` does this; `gui_vm.bat` runs it after building the image.) We did not test whether the default device type would also have worked.

On the target, the card shows up on the PCI bus:

```
# pci-tool -v | grep -B1 -A2 "reg: 04/"
        VMware, HD Audio Controller
    class/subclass/reg: 04/03/00
        Mixed Mode Multi-media Device
```

## Step 2 — put the files on the target

`mkqnximage` has no option for sound, so the files go in by hand. We kept them together in one folder on the data partition, listed in `local/snippets/data_files.custom` (see `gui_vm.bat`):

```
[uid=0 gid=0 perms=755] lantern/snd/io-snd=<QNX_TARGET>/x86_64/sbin/io-snd
[uid=0 gid=0 perms=755] lantern/snd/libasound.so.5=<QNX_TARGET>/x86_64/lib/libasound.so.5
[uid=0 gid=0 perms=755] lantern/snd/sndrv-ctrl-intel_hda.so=<QNX_TARGET>/x86_64/lib/dll/sndrv-ctrl-intel_hda.so
... and sndrv-mixer-hda.so, snd-swmix.so, snd-splitter.so, snd-restore.so,
    aplay, amixer, snd_info, io_snd_hda.conf
```

With `LD_LIBRARY_PATH=/data/lantern/snd:$LD_LIBRARY_PATH`, `io-snd` finds its driver DLLs there.

## Step 3 — start `io-snd`. It fails twice.

```
# io-snd -c /data/lantern/snd/io_snd_hda.conf
io-snd: Failed to mount sndrv DLLs
```

The reason is in the system log (`slog2info | grep io_snd`).

**First failure: a library name.**

```
ado_pci_device(vid=15ad,did=1977):
load_pciDll: Failed to dlopen(libpci.so)
Load PCI DLL failed
card_dll_init: Audio controller is not supported
```

`io-snd` opens the PCI library by the name `libpci.so`. The image only has `libpci.so.3.0` (in `/proc/boot`). Giving it the same file under the name it asks for gets past this:

```
ln -s /proc/boot/libpci.so.3.0 /data/lantern/snd/libpci.so
```

**Second failure: symbols nobody can see.**

```
unknown symbol: pci_device_find referenced from pci_hw-Intel_x86.so.3.1
unknown symbol: pci_device_read_vid referenced from pci_hw-Intel_x86.so.3.1
... (17 of them)
io-snd: Failed to mount sndrv DLLs
```

and in the log, `Unable to attach to PCI device -- vend=15ad dev=1977`.

The PCI library loads a hardware module, `pci_hw-Intel_x86.so`, and that module calls back into the library. `readelf -d` shows the module names only `libc` and `libgcc_s` as needed libraries, so it relies on the PCI library's symbols already being visible to the whole process. A program that links `libpci` in the ordinary way (`pci-tool` does) has them visible. A library brought in with `dlopen()`, as `io-snd` does, apparently does not. That is our reading of the messages; we have not seen the source.

Preloading the library makes its symbols global:

```
LD_PRELOAD=/proc/boot/libpci.so.3.0 io-snd -c ...
```

That alone still ended in `Failed to mount sndrv DLLs`. It worked once `io-snd` was also given the PCI settings that the system's own PCI server is started with (they are in the generated `ifs.build`; a shell that came in over ssh does not have them):

```
env LD_PRELOAD=/proc/boot/libpci.so.3.0 \
    PCI_HW_MODULE=pci_hw-Intel_x86.so \
    PCI_DEBUG_MODULE=pci_debug2.so PCI_SLOG_MODULE=pci_slog2.so \
    PCI_BKWD_COMPAT_MODULE=/proc/boot/pci_bkwd_compat.so \
    PCI_CAP_MODULE_DIR=/proc/boot PCI_HW_CONFIG_FILE=/proc/boot/pci_hw.cfg \
    /data/lantern/snd/io-snd -c /data/lantern/snd/io_snd_hda.conf &
```

We did not work out which of those variables is the one that matters. The whole sequence is in `vm_cmd_gui.sh`.

## What it looks like when it works

```
# ls /dev/snd
controlC0  pcmC0D0c  pcmC0D0p  pcmPreferredc  pcmPreferredp
# snd_info
Card 0:
    Id:HDA INTEL
    Name:HDA INTEL
# amixer
Simple mixer control 'Front',index=0,device=0,subdevice=0
  Front Left: Playback 64 [100%] [0.00dB] [on]
Simple mixer control 'PCM Mixer',index=0,device=0,subdevice=0
  Front Left: Playback 600 [100%] [0.00dB] [on]
# aplay -v snd_test.wav
Playing WAVE 'snd_test.wav' : Signed 16 bit Little Endian, Rate 48000 Hz, Stereo
Hardware PCM card 0 'HDA INTEL' device 0 subdevice 1
```

and the chime came out of the host's speakers. Nothing was muted by default.

There is also a capture device (`pcmC0D0c`) and an `Input Gain` control. Recording was **not** tried.

## Step 4 — play from your own program, without needing the packages to build

QNX Sound is an add-on. A program that links `-lasound` will not build on an SDP without it and will not start on a target without it. Lantern instead looks for the library when it runs and stays silent if it is not there (`gui/sound_qnx.c`):

```c
void *lib = dlopen("libasound.so.5", RTLD_NOW);
if (lib == NULL) {
    fprintf(stderr, "lantern: no sound (libasound not found)\n");
    return 0;
}
pcm_open       = dlsym(lib, "snd_pcm_open");
pcm_set_params = dlsym(lib, "snd_pcm_set_params");
pcm_writei     = dlsym(lib, "snd_pcm_writei");
pcm_recover    = dlsym(lib, "snd_pcm_recover");
```

Only five calls are needed, so their prototypes and the three constants (`SND_PCM_STREAM_PLAYBACK` = 0, `SND_PCM_FORMAT_S16_LE` = 2, `SND_PCM_ACCESS_RW_INTERLEAVED` = 3, as in `usr/include/alsa/asound.h`) are written out in the file. Opening and configuring the device is then two calls:

```c
pcm_open(&pcm, "default", PCM_STREAM_PLAYBACK, 0);
/* stereo, 48 kHz, 16 bit, about 60 ms of buffering */
pcm_set_params(pcm, PCM_FORMAT_S16_LE, PCM_ACCESS_RW_INTERLEAVED, 2, 48000, 1, 60000);
```

One thread produces 10 ms of sound at a time and writes it. The write blocks until the device wants more, and that is what paces the thread:

```c
while (running) {
    synth_render(buf, 480);                 /* 480 frames = 10 ms */
    long n = pcm_writei(pcm, buf, 480);
    if (n < 0 && pcm_recover(pcm, (int)n, 1) < 0) {
        usleep(100000);
    }
}
```

The thread is created at priority 21, above the UI (10), so that drawing a frame cannot make the sound stutter. (`pidin` showed one of `io-snd`'s own threads at 24.)

Two programs can have the device open at once: `lantern_carer`'s alert was heard while `lantern_gui` was running with the device open. The software mixer set up in `io_snd_hda.conf` allows that.

## Step 5 — something to play

Lantern has no audio files. A note is a few sine partials that fade at different speeds (`gui/synth.c`). Each partial is produced by a two-multiply recurrence, so nothing calls `sin()` while playing:

```c
float y = v->k[p] * v->y1[p] - v->y2[p];   /* k = 2 cos(w) */
v->y2[p] = v->y1[p];
v->y1[p] = y;
x += y * v->amp[p];
v->amp[p] *= v->fade[p];                    /* each partial fades at its own rate */
```

The same file is compiled on a development host, where `make preview` writes what the UI would have played to a WAV file. That is how the sounds were checked for clipping before they were ever heard on QNX.

## What this does not tell you

- It is one run on one machine with an experimental package. A later build of QNX Sound may not need either workaround, or may need different ones.
- Latency from asking for a note to hearing it was not measured. The buffer asked for is 60 ms.
- Real hardware was not tried. Neither was the USB driver, nor recording.
- The sample configuration sets `verbosity=0x3f`, which writes a great deal to the system log. That was useful here and is probably not what you want to leave on.
