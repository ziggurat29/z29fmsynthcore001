# Host build of the portable cores (FM synth, stream/console) + harness/tests.
# Run in the embeddedfmmidi-host container (tools/docker/host) from the repo root, e.g.:
#   MSYS_NO_PATHCONV=1 docker run --rm -v "$PWD:/w" -w /w embeddedfmmidi-host make -C host test

FMOPL   := ../fw/core/fmopl
FMPLAY  := ../fw/core/fmplay
FMDRO   := ../fw/core/fmdro
FMMIDI  := ../fw/core/fmmidi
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
#   make -C host BUILD=build/chips2 FM_SYNTH_CHIPS=2 build/chips2/mid_render
FM_SYNTH_CHIPS ?= 1
# the flags without any -I: the module-isolation gate below needs to hand each
# group its own include paths and only those, so it starts from these
CFLAGS_NOINC := -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -DFM_OPL3=$(FM_OPL3) -DFM_OPT_REGS=$(FM_OPT_REGS) -DFM_OPT_LIN=$(FM_OPT_LIN)
CFLAGS  := $(CFLAGS_NOINC) $(addprefix -I,$(FM_DIRS))
FM_SRC  := $(wildcard $(addsuffix /*.c,$(FM_DIRS)))
FM_HDR  := $(wildcard $(addsuffix /*.h,$(FM_DIRS)))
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
LED     := ../fw/core/led
LED_SRC := $(LED)/led.c $(LED)/led_cadences.c
# third-party FatFs: no -Werror
FATFS_FLAGS := -std=c11 -O2 -I$(DISK) -I$(FATFS)
# console with the RAM-costly features compiled out (history, TAB completion)
CON_MIN := -DCONSOLE_CFG_HISTORY_BYTES=0 -DCONSOLE_CFG_TAB_COMPLETE=0

.PHONY: all test modules modsize wav waves patches midi mid dro demo clean
all: $(BUILD)/render_wav $(BUILD)/render_patches $(BUILD)/test_fmop $(BUILD)/test_synth $(BUILD)/dro_render $(BUILD)/mid_render $(BUILD)/test_console $(BUILD)/test_console_min $(BUILD)/test_console_nopath $(BUILD)/test_filestore $(BUILD)/test_disk $(BUILD)/test_disk3 $(BUILD)/test_path $(BUILD)/test_vfs $(BUILD)/test_media $(BUILD)/test_script $(BUILD)/test_jobs $(BUILD)/test_player_ui $(BUILD)/test_opl_listen $(BUILD)/test_escdet $(BUILD)/test_led $(BUILD)/test_lamp $(BUILD)/console_demo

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

$(BUILD)/test_synth: ../tests/test_synth.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ ../tests/test_synth.c $(FM_SRC) -lm

# the same tests on the OPL2-only core (FM_OPL3=0, the development clamp): the
# flag is baked into $(CFLAGS), so it is overridden here and the binary carries
# its own name -- a -D on the command line alone would not rebuild one that was
# already built the other way, which is why the OPL3 and OPL2 builds can never
# be the same file (see BUILD= above)
$(BUILD)/test_synth_opl2: ../tests/test_synth.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -UFM_OPL3 -DFM_OPL3=0 -o $@ ../tests/test_synth.c $(FM_SRC) -lm

# and on OPL3 with the bank pool held at 175 entries, as the RAM-short boards
# build it (FM_BANK_SLOTS_MAX in their board.mk): one-byte bank index, a bank
# 4-op throughout refused (its own binary, for the same reason)
$(BUILD)/test_synth_slots175: ../tests/test_synth.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -DFM_BANK_SLOTS_MAX=175 -o $@ ../tests/test_synth.c $(FM_SRC) -lm

# and across two chips (FM_SYNTH_CHIPS=2, which no board builds yet): twice
# the voices, every chip's taken before a steal, the render their sum
$(BUILD)/test_synth_chips2: ../tests/test_synth.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -DFM_SYNTH_CHIPS=2 -o $@ ../tests/test_synth.c $(FM_SRC) -lm

$(BUILD)/test_fmop: ../tests/test_fmop.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ ../tests/test_fmop.c $(FM_SRC) -lm

$(BUILD)/test_opl_waves: ../tests/test_opl_waves.c $(FM_SRC) $(FM_HDR) | $(BUILD)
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
SRC_SRC := $(VFS)/vfs_src.c $(FMPLAY)/fm_src.c
$(BUILD)/test_vfs: ../tests/test_vfs.c $(VFS_SRC) $(SRC_SRC) $(wildcard $(VFS)/*.h) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o | $(BUILD)
	$(CC) $(CFLAGS) -I$(VFS) -I$(DISK) -I$(FATFS) -o $@ ../tests/test_vfs.c $(VFS_SRC) $(SRC_SRC) $(DISK_SRC) $(BUILD)/fatfs_ff.o $(BUILD)/fatfs_unicode.o

# app/media.c (picking files by what was typed) over vfs + console
APP     := ../fw/app
OPLPORT := ../fw/core/oplport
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

# app/opl_listen.c (the 'opl listen' port) and the wire format it decodes, on
# their own: the files are compiled into the test, with FreeRTOS's tick
# stubbed (tests/stubs). Only the app's own switch is passed -- what
# core/oplport reads it reads from its own OPLPORT_* defaults, which is
# exactly what a project dropping that directory in would get.
OPL_LISTEN_FLAGS := -DAPP_OPL_LISTEN=1 -I$(APP) -I$(OPLPORT) -I../fw/core/stream -I../tests/stubs

$(BUILD)/test_opl_listen: ../tests/test_opl_listen.c $(APP)/opl_listen.c $(APP)/opl_listen.h $(OPLPORT)/opl_wire.c $(OPLPORT)/opl_wire.h $(OPLPORT)/opl_link.c $(OPLPORT)/opl_link.h $(OPLPORT)/opl_sysex.c $(OPLPORT)/opl_sysex.h ../fw/core/stream/pkt7.c ../fw/core/stream/pkt7.h $(APP)/app.h ../tests/stubs/FreeRTOS.h ../tests/stubs/task.h | $(BUILD)
	$(CC) $(CFLAGS) $(OPL_LISTEN_FLAGS) -o $@ ../tests/test_opl_listen.c

# the '+++' detector in front of the listener (core/stream, portable: no stubs)
$(BUILD)/test_escdet: ../tests/test_escdet.c $(STR)/escdet.c $(STR)/escdet.h | $(BUILD)
	$(CC) $(CFLAGS) -I$(STR) -o $@ ../tests/test_escdet.c $(STR)/escdet.c

# the status lamp's cadence engine and its generated cadences (core/led,
# portable: no stubs, and only its own -I -- the group rests on nothing)
$(BUILD)/test_led: ../tests/test_led.c $(LED_SRC) $(wildcard $(LED)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -I$(LED) -o $@ ../tests/test_led.c $(LED_SRC)

# the lamp's policy over that engine (app/lamp.c): the peak scan, the log
# mapping and the envelope, read back off the engine a tick at a time. Also
# stubless -- lamp.c is handed the block and the rate it plays at and includes
# nothing of the board, which is the whole reason it can be tested here.
# fw/include is for AUDIO_BLOCK_FRAMES, the block size both writers agree on.
LAMP_FLAGS := -I$(APP) -I$(LED) -I../fw/include

$(BUILD)/test_lamp: ../tests/test_lamp.c $(APP)/lamp.c $(APP)/lamp.h $(LED_SRC) $(wildcard $(LED)/*.h) | $(BUILD)
	$(CC) $(CFLAGS) $(LAMP_FLAGS) -o $@ ../tests/test_lamp.c $(APP)/lamp.c $(LED_SRC)

$(BUILD)/console_demo: console_demo.c $(CON_SRC) $(CON_HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(CON_INC) -o $@ console_demo.c $(CON_SRC)

# ---- module isolation ------------------------------------------------------
# Every directory under fw/core/ is meant to be dropped into an unrelated
# project on its own, and no build above can see whether that is still true:
# they all compile the whole of fw/core/fm* together with every -I in force, so
# a stray #include or a call into another group costs nothing here. It cost
# plenty once -- fm_evplay.c named the GM MIDI synth directly, so a DRO-only
# build linked the entire MIDI layer behind it, about 11.8 KB that could never
# run. Nothing but a gate keeps that from growing back.
#
# So each group gets a probe main in ../tests/modules, built with ONLY that
# group's own include paths and ONLY the translation units of the groups it is
# allowed to rest on. A stray #include then has no header to find (it fails to
# compile) and a stray call has no definition to reach (it fails to link) --
# which also makes an `nm` check for, say, fm_synth_* in the DRO probe
# redundant: those objects are simply not in the link.
#
# These are LINK probes. They are built, not run: nothing in them asserts
# anything about behaviour, and a PASS line below is not coverage of any kind.
MODDIR  := ../tests/modules
# -Wshadow as fw/Makefile builds the firmware; the probes stay warning-clean
MOD_FLAGS := $(CFLAGS_NOINC) -Wshadow
MOD_OPL  := $(FMOPL)/fm_tables.c $(FMOPL)/fm_op.c $(FMOPL)/fm_env.c $(FMOPL)/fm_opl.c
MOD_PLAY := $(FMPLAY)/fm_src.c $(FMPLAY)/fm_evplay.c
MOD_DRO  := $(FMDRO)/fm_dro.c
# the GM layer as an event sink (no files), and the file player (no wire MIDI)
MOD_GM   := $(FMMIDI)/fm_patches.c $(FMMIDI)/fm_synth.c $(FMMIDI)/fm_midi.c $(FMMIDI)/fm_bank.c
MOD_SMF  := $(FMMIDI)/fm_patches.c $(FMMIDI)/fm_synth.c $(FMMIDI)/fm_evsynth.c $(FMMIDI)/fm_smf.c
# oplport takes no -D at all, and that is the point of the exercise: every
# OPLPORT_* switch defaults to "in" in the group's own headers, so a project
# that drops the directory in gets a working port -- both halves of it, and an
# identity reply for a full OPL3 build -- without being told anything. The
# firmware drives those same switches from its APP_* knobs (fw/Makefile); if
# that ever became the only way to get a usable default, this line would have
# to grow a -D again and the gate would say so.
MOD_PORT := $(OPLPORT)/opl_wire.c $(OPLPORT)/opl_link.c $(OPLPORT)/opl_sysex.c $(STR)/pkt7.c
# core/led rests on nothing at all -- <stdint.h> and its own two headers -- so
# its probe takes one -I and links the group alone. That is the claim worth a
# gate: the engine is ticked from a PWM interrupt on one board and from a task
# on another, and it manages not to know which only because nothing board-,
# RTOS- or HAL-shaped has ever been reachable from it.
MOD_LED  := $(LED_SRC)
MOD_SRC  := $(wildcard $(MODDIR)/*.c)

# one line per group, every group tried even after one fails (a single first
# error would hide how far the coupling spread), non-zero if any did
modules: $(MOD_SRC) | $(BUILD)
	@fail=0; \
	probe() { \
		name=$$1; shift; \
		if $(CC) $(MOD_FLAGS) "$$@" -o $(BUILD)/mod_$$name -lm >$(BUILD)/mod_$$name.log 2>&1; then \
			echo "modules: PASS  $$name"; \
		else \
			echo "modules: FAIL  $$name"; \
			echo "  $(CC) $(MOD_FLAGS) $$*"; \
			sed 's/^/  /' $(BUILD)/mod_$$name.log; \
			fail=1; \
		fi; \
	}; \
	probe fmopl   -I$(FMOPL) $(MODDIR)/p_fmopl.c $(MOD_OPL); \
	probe fmdro   -I$(FMOPL) -I$(FMPLAY) -I$(FMDRO) $(MODDIR)/p_fmdro.c $(MOD_OPL) $(MOD_PLAY) $(MOD_DRO); \
	probe fmmidi  -I$(FMOPL) -I$(FMMIDI) $(MODDIR)/p_fmmidi.c $(MOD_OPL) $(MOD_GM); \
	probe fmsmf   -I$(FMOPL) -I$(FMPLAY) -I$(FMMIDI) $(MODDIR)/p_fmsmf.c $(MOD_OPL) $(MOD_PLAY) $(MOD_SMF); \
	probe oplport -I$(STR) -I$(OPLPORT) $(MODDIR)/p_oplport.c $(MOD_PORT); \
	probe led     -I$(LED) $(MODDIR)/p_led.c $(MOD_LED); \
	exit $$fail

# ---- per-module code size -------------------------------------------------
# Sibling of the gate above: `modules` says the grouping still holds, this
# says what each group costs. The figures quoted in fw/core/*/README.md were
# taken by hand once; this is where they get refreshed from.
#
# These are host x86-64 figures and nothing more. ARM Thumb-2 code is a
# different size, so read them as the relative weight of one unit against
# another, never as firmware sizes; only the `const` tables in
# fmopl/fm_tables.c are the same bytes on any target.
#
# -Os, not the harness's -O2, because that is the shape the firmware is built
# in and at -O2 all of this is noticeably larger. No -Werror either: a size
# measurement that refuses to report because another optimisation level
# warned somewhere is a pointless failure mode -- a warning is printed and
# measured, only a compile that actually fails fails the target.
#
# Own object directory, like test_synth_opl2 has its own binary, so measuring
# never invalidates anything `test` built. FM_OPL3=0 (or FM_OPT_*=0) on the
# command line measures that build instead, which is where the second column
# in the group READMEs comes from.
MODSIZE_DIR   := $(BUILD)/modsize
MODSIZE_FLAGS := -std=c11 -Os -Wall -Wextra -DFM_OPL3=$(FM_OPL3) -DFM_OPT_REGS=$(FM_OPT_REGS) -DFM_OPT_LIN=$(FM_OPT_LIN)
# the FM groups are measured with the harness's include paths; oplport is
# measured the way the gate above links it -- its own group plus core/stream,
# and no -D, which is every part of the port compiled in (that is what the
# OPLPORT_* defaults are; set one to 0 and its unit is 32 bytes of text and
# the figure says nothing about the port)
MODSIZE_FM_INC   := $(addprefix -I,$(FM_DIRS))
MODSIZE_PORT_INC := -I$(OPLPORT) -I$(STR)
# a $(wildcard) per group, so a file added to a group turns up here unasked.
# pkt7.c is measured too, because oplport cannot link without it -- but under
# its own `stream` label and outside oplport's total: the file belongs to
# core/stream, it is generic framing, and it is not oplport's to pay for
MODSIZE_FMOPL   := $(wildcard $(FMOPL)/*.c)
MODSIZE_FMPLAY  := $(wildcard $(FMPLAY)/*.c)
MODSIZE_FMDRO   := $(wildcard $(FMDRO)/*.c)
MODSIZE_FMMIDI  := $(wildcard $(FMMIDI)/*.c)
MODSIZE_OPLPORT := $(wildcard $(OPLPORT)/*.c)
MODSIZE_LED     := $(wildcard $(LED)/*.c)
MODSIZE_STREAM  := $(STR)/pkt7.c

# one line per translation unit, a TOTAL line per group, a grand total last
# (which does include pkt7.c, since someone has to carry it); every group is
# measured even after one fails, as above
modsize: | $(BUILD)
	@mkdir -p $(MODSIZE_DIR)
	@fail=0; : >$(MODSIZE_DIR)/sizes.txt; \
	group() { \
		g=$$1; inc=$$2; shift 2; \
		for f in "$$@"; do \
			o=$(MODSIZE_DIR)/$$g.$$(basename $$f .c).o; \
			if $(CC) $(MODSIZE_FLAGS) $$inc -c $$f -o $$o 2>$$o.log; then \
				if [ -s $$o.log ]; then echo "modsize: WARN  $$g $$f"; sed 's/^/  /' $$o.log; fi; \
				size $$o | awk -v g=$$g -v n=$$f 'NR==2 { print g, n, $$1, $$2, $$3 }' >>$(MODSIZE_DIR)/sizes.txt; \
			else \
				echo "modsize: FAIL  $$g $$f"; \
				sed 's/^/  /' $$o.log; \
				fail=1; \
			fi; \
		done; \
	}; \
	group fmopl   "$(MODSIZE_FM_INC)" $(MODSIZE_FMOPL); \
	group fmplay  "$(MODSIZE_FM_INC)" $(MODSIZE_FMPLAY); \
	group fmdro   "$(MODSIZE_FM_INC)" $(MODSIZE_FMDRO); \
	group fmmidi  "$(MODSIZE_FM_INC)" $(MODSIZE_FMMIDI); \
	group oplport "$(MODSIZE_PORT_INC)" $(MODSIZE_OPLPORT); \
	group led     "-I$(LED)" $(MODSIZE_LED); \
	group stream  "$(MODSIZE_PORT_INC)" $(MODSIZE_STREAM); \
	awk 'function L(a,b,c,d,e){printf "modsize: %-8s %-21s text=%-6d data=%-5d bss=%d\n",a,b,c,d,e} $$1!=G{if(G!="")L(G,"TOTAL",gt,gd,gb);G=$$1;gt=gd=gb=0} {n=$$2;sub(/^\.\.\/fw\/core\//,"",n);L($$1,n,$$3,$$4,$$5);gt+=$$3;gd+=$$4;gb+=$$5;at+=$$3;ad+=$$4;ab+=$$5} END{if(G!="")L(G,"TOTAL",gt,gd,gb);L("all","GRAND TOTAL",at,ad,ab)}' $(MODSIZE_DIR)/sizes.txt; \
	exit $$fail

test: modules $(BUILD)/test_opl_listen $(BUILD)/test_escdet $(BUILD)/test_led $(BUILD)/test_lamp $(BUILD)/test_fmop $(BUILD)/test_synth $(BUILD)/test_console $(BUILD)/test_console_min $(BUILD)/test_console_nopath $(BUILD)/test_filestore $(BUILD)/test_disk $(BUILD)/test_disk3 $(BUILD)/test_path $(BUILD)/test_vfs $(BUILD)/test_media $(BUILD)/test_script $(BUILD)/test_jobs $(BUILD)/test_player_ui $(BUILD)/test_synth_opl2 $(BUILD)/test_synth_slots175 $(BUILD)/test_synth_chips2
	./$(BUILD)/test_fmop
	./$(BUILD)/test_synth
	./$(BUILD)/test_synth_opl2
	./$(BUILD)/test_synth_slots175
	./$(BUILD)/test_synth_chips2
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
	./$(BUILD)/test_led
	./$(BUILD)/test_lamp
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
