# Host build of the portable cores (FM synth, stream/console) + harness/tests.
# Run in the embeddedfmmidi-host container (tools/docker/host) from the repo root, e.g.:
#   MSYS_NO_PATHCONV=1 docker run --rm -v "$PWD:/w" -w /w embeddedfmmidi-host make -C host test

FM      := ../fw/core/fmsynth
BUILD   := build
CC      ?= gcc
# the host harness builds the synth core with OPL3 in, like the BlackPill;
# FM_OPL3=0 checks the OPL2-only build (what the BluePill gets)
FM_OPL3 ?= 1
# FM_OPT_REGS=1: the synth loop's register-pressure layout (fw/Makefile); the
# renders must not change. Use another BUILD= per value (no rebuild on a flag).
FM_OPT_REGS ?= 1
# FM_OPT_LIN=1: linear sine x interpolated gain amplitude path (fw/Makefile);
# NOT bit-identical (rounding differs). Use another BUILD= per value.
FM_OPT_LIN ?= 1
CFLAGS  := -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -DFM_OPL3=$(FM_OPL3) -DFM_OPT_REGS=$(FM_OPT_REGS) -DFM_OPT_LIN=$(FM_OPT_LIN) -I$(FM)
FM_SRC  := $(wildcard $(FM)/*.c)
STR     := ../fw/core/stream
CON     := ../fw/core/console
CON_INC := -I$(STR) -I$(CON)
CON_SRC := $(STR)/stream.c $(STR)/fmt.c $(CON)/lineed.c $(CON)/console.c $(CON)/glob.c
CON_HDR := $(wildcard $(STR)/*.h $(CON)/*.h)
FS      := ../fw/core/filestore
FS_SRC  := $(wildcard $(FS)/*.c)
DISK    := ../fw/core/disk
FATFS   := ../fw/third_party/fatfs
DISK_SRC := $(wildcard $(DISK)/*.c)
VFS     := ../fw/core/vfs
# third-party FatFs: no -Werror
FATFS_FLAGS := -std=c11 -O2 -I$(DISK) -I$(FATFS)
# console with the RAM-costly features compiled out (history, TAB completion)
CON_MIN := -DCONSOLE_CFG_HISTORY_BYTES=0 -DCONSOLE_CFG_TAB_COMPLETE=0

.PHONY: all test wav waves patches midi mid dro demo clean
all: $(BUILD)/render_wav $(BUILD)/render_patches $(BUILD)/test_fmop $(BUILD)/test_synth $(BUILD)/dro_render $(BUILD)/mid_render $(BUILD)/test_console $(BUILD)/test_console_min $(BUILD)/test_console_nopath $(BUILD)/test_filestore $(BUILD)/test_disk $(BUILD)/test_disk3 $(BUILD)/test_path $(BUILD)/test_vfs $(BUILD)/test_media $(BUILD)/test_script $(BUILD)/test_jobs $(BUILD)/test_player_ui $(BUILD)/test_opl_listen $(BUILD)/test_escdet $(BUILD)/console_demo

$(BUILD):
	mkdir -p $@

$(BUILD)/render_wav: render_wav.c $(FM_SRC) $(wildcard $(FM)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ render_wav.c $(FM_SRC) -lm

$(BUILD)/render_patches: render_patches.c $(FM_SRC) $(wildcard $(FM)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ render_patches.c $(FM_SRC) -lm

$(BUILD)/dro_render: dro_render.c hostargs.h $(FM_SRC) $(wildcard $(FM)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ dro_render.c $(FM_SRC) -lm

$(BUILD)/mid_render: mid_render.c hostargs.h $(FM_SRC) $(wildcard $(FM)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ mid_render.c $(FM_SRC) -lm

$(BUILD)/test_synth: ../tests/test_synth.c $(FM_SRC) $(wildcard $(FM)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ ../tests/test_synth.c $(FM_SRC) -lm

$(BUILD)/test_fmop: ../tests/test_fmop.c $(FM_SRC) $(wildcard $(FM)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ ../tests/test_fmop.c $(FM_SRC) -lm

$(BUILD)/test_opl_waves: ../tests/test_opl_waves.c $(FM_SRC) $(wildcard $(FM)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ ../tests/test_opl_waves.c $(FM_SRC) -lm

$(BUILD)/test_console: ../tests/test_console.c $(CON_SRC) $(CON_HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(CON_INC) -o $@ ../tests/test_console.c $(CON_SRC)

$(BUILD)/test_console_min: ../tests/test_console.c $(CON_SRC) $(CON_HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(CON_INC) $(CON_MIN) -o $@ ../tests/test_console.c $(CON_SRC)

# TAB completion without paths (as on a build without files)
$(BUILD)/test_console_nopath: ../tests/test_console.c $(CON_SRC) $(CON_HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(CON_INC) -DCONSOLE_CFG_TAB_PATHS=0 -o $@ ../tests/test_console.c $(CON_SRC)

$(BUILD)/test_filestore: ../tests/test_filestore.c $(FS_SRC) $(wildcard $(FS)/*.h) $(STR)/stream.h | $(BUILD)
	$(CC) $(CFLAGS) -I$(FS) -I$(STR) -o $@ ../tests/test_filestore.c $(FS_SRC)

$(BUILD)/fatfs_ff.o: $(FATFS)/ff.c $(FATFS)/ff.h $(DISK)/ffconf.h | $(BUILD)
	$(CC) $(FATFS_FLAGS) -c -o $@ $<

$(BUILD)/fatfs_unicode.o: $(FATFS)/ffunicode.c $(FATFS)/ff.h $(DISK)/ffconf.h | $(BUILD)
	$(CC) $(FATFS_FLAGS) -c -o $@ $<

$(BUILD)/test_disk: ../tests/test_disk.c $(DISK_SRC) $(wildcard $(DISK)/*.h) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o | $(BUILD)
	$(CC) $(CFLAGS) -I$(DISK) -I$(FATFS) -o $@ ../tests/test_disk.c $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o

# the drive's cache as on the BlackPill (fw/Makefile NOR_CACHE_BLOCKS)
$(BUILD)/test_disk3: ../tests/test_disk.c $(DISK_SRC) $(wildcard $(DISK)/*.h) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o | $(BUILD)
	$(CC) $(CFLAGS) -I$(DISK) -I$(FATFS) -DNORDISK_CACHE_BLOCKS=3 -o $@ ../tests/test_disk.c $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o

$(BUILD)/test_path: ../tests/test_path.c $(VFS)/path.c $(VFS)/path.h | $(BUILD)
	$(CC) $(CFLAGS) -I$(VFS) -o $@ ../tests/test_path.c $(VFS)/path.c

VFS_SRC := $(VFS)/path.c $(VFS)/vfs.c $(VFS)/vfs_fat.c
# a file as a byte source the caller owns: vfs over the synth core's fm_src
SRC_SRC := $(VFS)/vfs_src.c $(FM)/fm_src.c
$(BUILD)/test_vfs: ../tests/test_vfs.c $(VFS_SRC) $(SRC_SRC) $(wildcard $(VFS)/*.h) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o | $(BUILD)
	$(CC) $(CFLAGS) -I$(VFS) -I$(DISK) -I$(FATFS) -o $@ ../tests/test_vfs.c $(VFS_SRC) $(SRC_SRC) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o

# app/media.c (picking files by what was typed) over vfs + console
APP     := ../fw/app
MEDIA_FLAGS := -DAPP_FS=1 -DAPP_DISK=0 -I$(APP) -I$(VFS) -I$(DISK) -I$(FATFS) $(CON_INC)

$(BUILD)/test_media: ../tests/test_media.c $(APP)/media.c $(APP)/media.h $(VFS_SRC) $(CON_SRC) $(CON_HDR) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o | $(BUILD)
	$(CC) $(CFLAGS) $(MEDIA_FLAGS) -o $@ ../tests/test_media.c $(APP)/media.c $(VFS_SRC) $(CON_SRC) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o

# app/script.c (command scripts: streamed, nested) over vfs + console
SCRIPT_FLAGS := -DAPP_FS=1 -DAPP_DISK=0 -I$(APP) -I$(VFS) -I$(DISK) -I$(FATFS) $(CON_INC)

$(BUILD)/test_script: ../tests/test_script.c $(APP)/script.c $(APP)/app.h $(VFS_SRC) $(SRC_SRC) $(CON_SRC) $(CON_HDR) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o | $(BUILD)
	$(CC) $(CFLAGS) $(SCRIPT_FLAGS) -o $@ ../tests/test_script.c $(APP)/script.c $(VFS_SRC) $(SRC_SRC) $(CON_SRC) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o

# app/jobs.c + app/clock.c (jobs against fake ticks and a fake clock, their
# scripts run by the real runner) over vfs + console
JOBS_FLAGS := -DAPP_FS=1 -DAPP_DISK=0 -DAPP_RTC=1 -DAPP_JOBS=1 -I$(APP) -I../fw/include -I$(VFS) -I$(DISK) -I$(FATFS) $(CON_INC)

$(BUILD)/test_jobs: ../tests/test_jobs.c $(APP)/jobs.c $(APP)/clock.c $(APP)/script.c $(APP)/app.h ../fw/include/board.h $(VFS_SRC) $(SRC_SRC) $(CON_SRC) $(CON_HDR) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o | $(BUILD)
	$(CC) $(CFLAGS) $(JOBS_FLAGS) -o $@ ../tests/test_jobs.c $(APP)/jobs.c $(APP)/clock.c $(APP)/script.c $(VFS_SRC) $(SRC_SRC) $(CON_SRC) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o

# app/player_ui.c (the 'player' screen) against a fake player and terminal
PUI_FLAGS := -DAPP_FS=1 -DAPP_FILES=1 -DAPP_SEEK=1 -DAPP_PLAYER_UI=1 -I$(APP) -I../fw/include -I$(VFS) $(CON_INC)

$(BUILD)/test_player_ui: ../tests/test_player_ui.c $(APP)/player_ui.c $(APP)/app.h $(APP)/synth.h $(APP)/player.h $(CON_SRC) $(CON_HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(PUI_FLAGS) -o $@ ../tests/test_player_ui.c $(APP)/player_ui.c $(CON_SRC)

# app/opl_listen.c (the 'opl listen' register decoder) on its own: the
# file is compiled into the test, with FreeRTOS's tick stubbed (tests/stubs)
OPL_LISTEN_FLAGS := -DAPP_OPL_LISTEN=1 -DAPP_DEVICE=0 -I$(APP) -I../fw/core/stream -I../tests/stubs

$(BUILD)/test_opl_listen: ../tests/test_opl_listen.c $(APP)/opl_listen.c $(APP)/opl_listen.h $(APP)/opl_link.c $(APP)/opl_link.h $(APP)/opl_sysex.c $(APP)/opl_sysex.h ../fw/core/stream/pkt7.c ../fw/core/stream/pkt7.h $(APP)/app.h ../tests/stubs/FreeRTOS.h ../tests/stubs/task.h | $(BUILD)
	$(CC) $(CFLAGS) $(OPL_LISTEN_FLAGS) -o $@ ../tests/test_opl_listen.c

# the '+++' detector in front of the listener (core/stream, portable: no stubs)
$(BUILD)/test_escdet: ../tests/test_escdet.c $(STR)/escdet.c $(STR)/escdet.h | $(BUILD)
	$(CC) $(CFLAGS) -I$(STR) -o $@ ../tests/test_escdet.c $(STR)/escdet.c

$(BUILD)/console_demo: console_demo.c $(CON_SRC) $(CON_HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(CON_INC) -o $@ console_demo.c $(CON_SRC)

test: $(BUILD)/test_opl_listen $(BUILD)/test_escdet $(BUILD)/test_fmop $(BUILD)/test_synth $(BUILD)/test_console $(BUILD)/test_console_min $(BUILD)/test_console_nopath $(BUILD)/test_filestore $(BUILD)/test_disk $(BUILD)/test_disk3 $(BUILD)/test_path $(BUILD)/test_vfs $(BUILD)/test_media $(BUILD)/test_script $(BUILD)/test_jobs $(BUILD)/test_player_ui
	./$(BUILD)/test_fmop
	./$(BUILD)/test_synth
	./$(BUILD)/test_filestore
	./$(BUILD)/test_disk
	./$(BUILD)/test_disk3
	./$(BUILD)/test_path
	./$(BUILD)/test_vfs
	./$(BUILD)/test_media
	./$(BUILD)/test_script
	./$(BUILD)/test_jobs
	./$(BUILD)/test_player_ui
	./$(BUILD)/test_opl_listen
	./$(BUILD)/test_escdet
	./$(BUILD)/test_console
	./$(BUILD)/test_console_min
	./$(BUILD)/test_console_nopath
	@# help text stripped: compile check only (the tests assert on help strings)
	$(CC) $(CFLAGS) $(CON_INC) $(CON_MIN) -DCONSOLE_CFG_HELP_TEXT=0 -fsyntax-only $(CON_SRC)

# interactive: docker run -it ... make -C host demo
demo: $(BUILD)/console_demo
	./$(BUILD)/console_demo

wav: $(BUILD)/render_wav
	./$(BUILD)/render_wav $(BUILD)/tone440.wav 440 1

# every wave 0-7 through every operator role (fb modulator, pm carrier, 2-op,
# 4-op, rhythm) -> build/waves.raw (int16 stereo), for `cmp` between two
# builds of the core that must be bit-identical (e.g. BUILD=build/r0 and
# BUILD=build/r1 FM_OPT_REGS=1)
waves: $(BUILD)/test_opl_waves
	./$(BUILD)/test_opl_waves $(BUILD)/waves.raw

# every built-in patch: arpeggio + chord each -> build/patches.wav
patches: $(BUILD)/render_patches
	./$(BUILD)/render_patches $(BUILD)/patches.wav

# the MIDI layer: bend, vibrato, expression, sustain pedal, GM drums -> build/midi_demo.wav
midi: $(BUILD)/render_patches
	./$(BUILD)/render_patches $(BUILD)/midi_demo.wav midi

# every DOSBox capture in DRO_DIR/*.dro -> build/<dir name>/<name>.wav (44.1 kHz);
# e.g. DRO_DIR=../temp/dune2dro for tools/adl2dro's output.
# STEREO=1 (here and in `mid`) renders stereo, as the board plays it. These two
# targets pass `--mono` or `--stereo` EXPLICITLY, never relying on the
# renderer's own default (which is stereo): `dro`'s output is compared against
# DOSBox's mono capture by tools/dro_compare.py, so mono has to stay this
# target's default no matter what the tool does on its own.
DRO_DIR ?= ../temp/dosboxcapture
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
# (32 kHz, the board's rate); e.g. MID_DIR=../temp/mymidi for another folder
# BANK=path.fmb plays them with an instrument bank (tools/learn_bank.py), passed
# as `-b`; BANK=auto picks each song's own bank as the board does (<song>.fmb,
# else default.fmb in the song's folder, else the built-in patches)
MID_DIR ?= ../local/extracts/dune2
BANK ?=
STEREO ?=
mid: $(BUILD)/mid_render
	@mkdir -p $(BUILD)/mid
	@for f in "$(MID_DIR)"/*.mid "$(MID_DIR)"/*/*.mid; do [ -f "$$f" ] || continue; \
		./$(BUILD)/mid_render "$$f" "$(BUILD)/mid/$$(basename "$$f" .mid).wav" $(if $(BANK),-b $(BANK)) $(if $(STEREO),--stereo,--mono) \
		|| exit 1; done

clean:
	rm -rf $(BUILD)
