# Havenby Lantern - build for QNX 8.0 with qcc (Linux or Windows host with make).
# Source the SDP environment first:  source ~/qnx800/qnxsdp-env.sh
# On Windows without make, run build.bat instead.
#
#   make            build the six QNX programs into build/
#   make ARCH=aarch64le   build for 64-bit ARM (for example Raspberry Pi)
#   make gui        build the graphical UI (needs the QNX Screen packages)
#   make test       build and run the host unit tests with the host compiler
#   make preview    draw the graphical UI into pictures on the host (no QNX)

ARCH   ?= x86_64
QCC    ?= qcc -Vgcc_nto$(ARCH)
CFLAGS ?= -std=gnu11 -O2 -g -Wall -Wextra
CFLAGS += -Iinclude
OUT    := build

CORE_RULES   := src/rules.c
CORE_JOURNAL := src/journal.c
CORE_STATE   := src/state.c
HDRS         := $(wildcard include/*.h)

PROGS := $(OUT)/lantern_alertd $(OUT)/lantern_scored $(OUT)/lantern_watch \
         $(OUT)/lantern_ui $(OUT)/lantern_latbench $(OUT)/lantern_carer

all: $(PROGS)

$(OUT):
	mkdir -p $(OUT)

$(OUT)/lantern_alertd: src/alertd.c $(CORE_RULES) $(CORE_JOURNAL) $(HDRS) | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/alertd.c $(CORE_RULES) $(CORE_JOURNAL)

$(OUT)/lantern_scored: src/scored.c $(CORE_RULES) $(CORE_JOURNAL) $(CORE_STATE) $(HDRS) | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/scored.c $(CORE_RULES) $(CORE_JOURNAL) $(CORE_STATE)

$(OUT)/lantern_watch: src/watch.c $(HDRS) | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/watch.c

$(OUT)/lantern_ui: src/ui.c $(CORE_RULES) $(HDRS) | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/ui.c $(CORE_RULES)

$(OUT)/lantern_latbench: src/latbench.c $(HDRS) | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/latbench.c

# The caregiver's end. It borrows the UI's synthesizer for its alert sound and
# finds QNX Sound at run time, so it builds and runs without the Sound packages.
$(OUT)/lantern_carer: src/carer.c gui/synth.c gui/sound_qnx.c $(CORE_RULES) $(HDRS) | $(OUT)
	$(QCC) $(CFLAGS) -Igui -o $@ src/carer.c gui/synth.c gui/sound_qnx.c $(CORE_RULES) -lm

# The graphical UI. Drawing is done in software; Screen only shows the result.
# zlib is linked statically so the target needs no extra library.
GUI_CORE := gui/app.c gui/idle.c gui/yarn.c gui/autopilot.c gui/synth.c gui/scene.c gui/gfx.c $(CORE_RULES)
GUI_HDRS := $(wildcard gui/*.h)

gui: $(OUT)/lantern_gui

$(OUT)/lantern_gui: gui/main_qnx.c gui/backend_qnx.c gui/sound_qnx.c $(GUI_CORE) $(HDRS) $(GUI_HDRS) | $(OUT)
	$(QCC) $(CFLAGS) -Igui -o $@ gui/main_qnx.c gui/backend_qnx.c gui/sound_qnx.c $(GUI_CORE) \
	    -lscreen -Wl,-Bstatic -lz -Wl,-Bdynamic -lm

# The same drawing code on the host, with stand-in servers: it walks through
# the screens by script and writes pictures (PPM) and the sound it would have
# made (WAV) to build/preview.
preview: | $(OUT)
	cc -std=gnu11 -O2 -Wall -Wextra -Iinclude -Igui -o $(OUT)/lantern_gui_host \
	    gui/main_host.c gui/backend_demo.c gui/sound_host.c $(GUI_CORE) -lz -lm -lpthread
	mkdir -p $(OUT)/preview
	$(OUT)/lantern_gui_host gui/assets $(OUT)/preview

# Host unit tests for the OS-independent core (no QNX needed).
test: | $(OUT)
	cc -std=c11 -Wall -Wextra -g -Iinclude -o $(OUT)/test_core \
	    tests/test_core.c $(CORE_RULES) $(CORE_JOURNAL) $(CORE_STATE)
	$(OUT)/test_core

clean:
	rm -rf $(OUT)

.PHONY: all gui preview test clean
