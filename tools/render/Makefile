# Host renderers: example programs built on the core. With gcc and make:
#   make -C tools/render
# (build-win.bat is the MSVC equivalent.)

FMOPL   := ../../fmopl
FMPLAY  := ../../fmplay
FMDRO   := ../../fmdro
FMMIDI  := ../../fmmidi
FM_DIRS := $(FMOPL) $(FMPLAY) $(FMDRO) $(FMMIDI)
BUILD   := build
CC      ?= gcc
# the host harness builds the synth core with OPL3 in, like the BlackPill;
# FM_OPL3=0 checks the OPL2-only build -- a development clamp, not any board's:
# fw/Makefile and fw/boards/bluepill_f103/board.mk both default FM_OPL3 ?= 1
FM_OPL3 ?= 1
# FM_OPT_REGS=1: the synth loop's register-pressure layout (fw/Makefile); the
# renders must not change. Use another BUILD= per value (no rebuild on a flag).
FM_OPT_REGS ?= 1
# FM_OPT_LIN=1: linear sine x interpolated gain amplitude path (fw/Makefile);
# NOT bit-identical (rounding differs). Use another BUILD= per value.
FM_OPT_LIN ?= 1
# FM_SYNTH_CHIPS: OPL chips mid_render's MIDI synth plays across (fm_synth.h),
# 18 voices each. 1 is what every board builds; 2 renders a song too busy for
# one chip without the steals. mid_render only (the tests build their own chip
# counts), and use another BUILD= per value (no rebuild on a flag), e.g.
#   make -C tools/render BUILD=build/chips2 FM_SYNTH_CHIPS=2 build/chips2/mid_render
FM_SYNTH_CHIPS ?= 1
# the flags without any -I: the module-isolation gate below needs to hand each
# group its own include paths and only those, so it starts from these
CFLAGS_NOINC := -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -DFM_OPL3=$(FM_OPL3) -DFM_OPT_REGS=$(FM_OPT_REGS) -DFM_OPT_LIN=$(FM_OPT_LIN)
CFLAGS  := $(CFLAGS_NOINC) $(addprefix -I,$(FM_DIRS))
FM_SRC  := $(wildcard $(addsuffix /*.c,$(FM_DIRS)))
FM_HDR  := $(wildcard $(addsuffix /*.h,$(FM_DIRS)))

.PHONY: all wav patches midi mid dro clean
all: $(BUILD)/render_wav $(BUILD)/render_patches $(BUILD)/dro_render $(BUILD)/mid_render

$(BUILD):
	mkdir -p $@

$(BUILD)/render_wav: render_wav.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ render_wav.c $(FM_SRC) -lm

$(BUILD)/render_patches: render_patches.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ render_patches.c $(FM_SRC) -lm

$(BUILD)/dro_render: dro_render.c hostargs.h $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ dro_render.c $(FM_SRC) -lm

$(BUILD)/mid_render: mid_render.c hostargs.h $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -DFM_SYNTH_CHIPS=$(FM_SYNTH_CHIPS) -o $@ mid_render.c $(FM_SRC) -lm

wav: $(BUILD)/render_wav
	./$(BUILD)/render_wav $(BUILD)/tone440.wav 440 1

# every built-in patch: arpeggio + chord each -> build/patches.wav
patches: $(BUILD)/render_patches
	./$(BUILD)/render_patches $(BUILD)/patches.wav

# the MIDI layer: bend, vibrato, expression, sustain pedal, GM drums -> build/midi_demo.wav
midi: $(BUILD)/render_patches
	./$(BUILD)/render_patches $(BUILD)/midi_demo.wav midi

# every DOSBox capture in DRO_DIR/*.dro -> build/<dir name>/<name>.wav (44.1 kHz);
# e.g. DRO_DIR=../../temp/dune2dro for tools/adl2dro's output.
# STEREO=1 (here and in `mid`) renders stereo, as the board plays it. These two
# targets pass `--mono` or `--stereo` EXPLICITLY, never relying on the
# renderer's own default (which is stereo): `dro`'s output is compared against
# DOSBox's mono capture by tools/dro_compare.py, so mono has to stay this
# target's default no matter what the tool does on its own.
DRO_DIR ?= ../../temp/dosboxcapture
# (a shell glob, not $(wildcard): names may have spaces, "DUNE4_06-Ambient 05.dro";
# the old .wavs go first, so renamed captures leave none behind)
DRO_OUT := $(BUILD)/$(notdir $(abspath $(DRO_DIR)))
dro: $(BUILD)/dro_render
	@mkdir -p $(DRO_OUT)
	@rm -f $(DRO_OUT)/*.wav
	@n=0; for f in "$(DRO_DIR)"/*.dro; do [ -f "$$f" ] || continue; \
		./$(BUILD)/dro_render "$$f" "$(DRO_OUT)/$$(basename "$$f" .dro).wav" $(if $(STEREO),--stereo,--mono) >/dev/null || exit 1; n=$$((n + 1)); done; \
	echo "$$n capture(s) -> $(DRO_OUT)"

# every MIDI file in MID_DIR/*.mid and MID_DIR/*/*.mid -> build/mid/<name>.wav
# (32 kHz, the board's rate); e.g. MID_DIR=../../temp/mymidi for another folder
# BANK=path.fmb plays them with an instrument bank (tools/learn_bank.py), passed
# as `-b`; BANK=auto picks each song's own bank as the board does (<song>.fmb,
# else default.fmb in the song's folder, else the built-in patches)
MID_DIR ?= ../../local/extracts/dune2
BANK ?=
STEREO ?=
mid: $(BUILD)/mid_render
	@mkdir -p $(BUILD)/mid
	@for f in "$(MID_DIR)"/*.mid "$(MID_DIR)"/*/*.mid; do [ -f "$$f" ] || continue; \
		./$(BUILD)/mid_render "$$f" "$(BUILD)/mid/$$(basename "$$f" .mid).wav" $(if $(BANK),-b $(BANK)) $(if $(STEREO),--stereo,--mono) \
		|| exit 1; done

clean:
	rm -rf $(BUILD)
