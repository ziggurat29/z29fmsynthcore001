# Host tests of the core: the C harnesses and the module-isolation probes.
#   make -C tests test
# The Python tests run from the repository root with pytest.

FMOPL   := ../fmopl
FMPLAY  := ../fmplay
FMDRO   := ../fmdro
FMMIDI  := ../fmmidi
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
# the flags without any -I: the module-isolation gate below needs to hand each
# group its own include paths and only those, so it starts from these
CFLAGS_NOINC := -std=c11 -O2 -Wall -Wextra -Werror -D_DEFAULT_SOURCE -DFM_OPL3=$(FM_OPL3) -DFM_OPT_REGS=$(FM_OPT_REGS) -DFM_OPT_LIN=$(FM_OPT_LIN)
CFLAGS  := $(CFLAGS_NOINC) $(addprefix -I,$(FM_DIRS))
FM_SRC  := $(wildcard $(addsuffix /*.c,$(FM_DIRS)))
FM_HDR  := $(wildcard $(addsuffix /*.h,$(FM_DIRS)))
OPLPORT := ../oplport

.PHONY: all test modules modsize waves clean
all: $(BUILD)/test_fmop $(BUILD)/test_synth $(BUILD)/test_synth_opl2 $(BUILD)/test_synth_slots175 $(BUILD)/test_synth_chips2

$(BUILD):
	mkdir -p $@

$(BUILD)/test_synth: test_synth.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ test_synth.c $(FM_SRC) -lm

# the same tests on the OPL2-only core (FM_OPL3=0, the development clamp): the
# flag is baked into $(CFLAGS), so it is overridden here and the binary carries
# its own name -- a -D on the command line alone would not rebuild one that was
# already built the other way, which is why the OPL3 and OPL2 builds can never
# be the same file (see BUILD= above)
$(BUILD)/test_synth_opl2: test_synth.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -UFM_OPL3 -DFM_OPL3=0 -o $@ test_synth.c $(FM_SRC) -lm

# and on OPL3 with the bank pool held at 175 entries, as the RAM-short boards
# build it (FM_BANK_SLOTS_MAX in their board.mk): one-byte bank index, a bank
# 4-op throughout refused (its own binary, for the same reason)
$(BUILD)/test_synth_slots175: test_synth.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -DFM_BANK_SLOTS_MAX=175 -o $@ test_synth.c $(FM_SRC) -lm

# and across two chips (FM_SYNTH_CHIPS=2, which no board builds yet): twice
# the voices, every chip's taken before a steal, the render their sum
$(BUILD)/test_synth_chips2: test_synth.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -DFM_SYNTH_CHIPS=2 -o $@ test_synth.c $(FM_SRC) -lm

$(BUILD)/test_fmop: test_fmop.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ test_fmop.c $(FM_SRC) -lm

$(BUILD)/test_opl_waves: test_opl_waves.c $(FM_SRC) $(FM_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ test_opl_waves.c $(FM_SRC) -lm

# ---- module isolation ------------------------------------------------------
# Every group directory is meant to be dropped into an unrelated
# project on its own, and no build above can see whether that is still true:
# they all compile the whole of every fm* group together with every -I in force, so
# a stray #include or a call into another group costs nothing here. It cost
# plenty once -- fm_evplay.c named the GM MIDI synth directly, so a DRO-only
# build linked the entire MIDI layer behind it, about 11.8 KB that could never
# run. Nothing but a gate keeps that from growing back.
#
# So each group gets a probe main in modules, built with ONLY that
# group's own include paths and ONLY the translation units of the groups it is
# allowed to rest on. A stray #include then has no header to find (it fails to
# compile) and a stray call has no definition to reach (it fails to link) --
# which also makes an `nm` check for, say, fm_synth_* in the DRO probe
# redundant: those objects are simply not in the link.
#
# These are LINK probes. They are built, not run: nothing in them asserts
# anything about behaviour, and a PASS line below is not coverage of any kind.
MODDIR  := modules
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
MOD_PORT := $(OPLPORT)/opl_wire.c $(OPLPORT)/opl_link.c $(OPLPORT)/opl_sysex.c $(OPLPORT)/pkt7.c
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
	probe oplport -I$(OPLPORT) $(MODDIR)/p_oplport.c $(MOD_PORT); \
	exit $$fail

# ---- per-module code size -------------------------------------------------
# Sibling of the gate above: `modules` says the grouping still holds, this
# says what each group costs. The figures quoted in */README.md were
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
MODSIZE_PORT_INC := -I$(OPLPORT)
# a $(wildcard) per group, so a file added to a group turns up here unasked.
MODSIZE_FMOPL   := $(wildcard $(FMOPL)/*.c)
MODSIZE_FMPLAY  := $(wildcard $(FMPLAY)/*.c)
MODSIZE_FMDRO   := $(wildcard $(FMDRO)/*.c)
MODSIZE_FMMIDI  := $(wildcard $(FMMIDI)/*.c)
MODSIZE_OPLPORT := $(wildcard $(OPLPORT)/*.c)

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
	awk 'function L(a,b,c,d,e){printf "modsize: %-8s %-21s text=%-6d data=%-5d bss=%d\n",a,b,c,d,e} $$1!=G{if(G!="")L(G,"TOTAL",gt,gd,gb);G=$$1;gt=gd=gb=0} {n=$$2;sub(/^\.\.\//,"",n);L($$1,n,$$3,$$4,$$5);gt+=$$3;gd+=$$4;gb+=$$5;at+=$$3;ad+=$$4;ab+=$$5} END{if(G!="")L(G,"TOTAL",gt,gd,gb);L("all","GRAND TOTAL",at,ad,ab)}' $(MODSIZE_DIR)/sizes.txt; \
	exit $$fail

test: modules $(BUILD)/test_fmop $(BUILD)/test_synth $(BUILD)/test_synth_opl2 $(BUILD)/test_synth_slots175 $(BUILD)/test_synth_chips2
	./$(BUILD)/test_fmop
	./$(BUILD)/test_synth
	./$(BUILD)/test_synth_opl2
	./$(BUILD)/test_synth_slots175
	./$(BUILD)/test_synth_chips2

# every wave 0-7 through every operator role (fb modulator, pm carrier, 2-op,
# 4-op, rhythm) -> build/waves.raw (int16 stereo), for `cmp` between two
# builds of the core that must be bit-identical (e.g. BUILD=build/r0 and
# BUILD=build/r1 FM_OPT_REGS=1)
waves: $(BUILD)/test_opl_waves
	./$(BUILD)/test_opl_waves $(BUILD)/waves.raw

clean:
	rm -rf $(BUILD)
