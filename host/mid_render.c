/* Host harness: render a Standard MIDI File through the MIDI synth to WAV.
 *
 *   mid_render IN.mid OUT.wav [-r|--rate HZ] [-l|--loops N] [-d|--drums MODE]
 *                            [-b|--bank auto|PATH] [-s|--stereo] [-D|--no-dc-block]
 *
 * Rate defaults to 32000 (the board's). Loops: extra passes from the loop
 * point (CC111 / CC116) or the start. Drums: channel 10 through OPL rhythm
 * mode (default), with the bank's percussion, or as an ordinary channel. Bank:
 * an FMBK file (fm_bank.h; tools/learn_bank.py); its flags choose the drum
 * mode unless --drums is given. '--bank auto' picks the one the board's own
 * player would (fw/app/midi_cmds.c): the song's own <song>.fmb, else
 * default.fmb beside it, else the built-in patches. Writes 16-bit stereo
 * (CC10 pan, as the board plays it), or with --mono one channel with that
 * panning folded to (L + R) / 2; an OPL2-only build (FM_OPL3=0) cannot pan
 * and is always mono. Renders up to 3 s
 * past the end (release tails), prints voice statistics (peak and clipped
 * cover both channels' samples). The output DC blocker is on, as on the
 * board; --no-dc-block renders without it (A/B).
 *
 * The synth plays across FM_SYNTH_CHIPS OPL chips (fm_synth.h), fixed when it
 * is built: 1 as every board builds it, or e.g. 2 for a song too busy for one
 * chip (host/Makefile FM_SYNTH_CHIPS=, build-win.bat likewise). --help and the
 * closing line say which.
 *
 * Every option also has the one-letter spelling it has always had, and may now
 * come before, after or between the file names (hostargs.h).
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "fm_smf.h"
#include "fm_bank.h"
#include "hostargs.h"

static fm_synth_t g_s;
static fm_smf_t g_m;
static fm_bank_store_t g_bank;
static fm_instr_t g_pool[FM_BANK_SLOTS_MAX];
static FILE *g_f;

/* 4-op notes the synth can hold at once: an OPL3 chip pairs channels 0+3,
 * 1+4, 2+5, 9+12, 10+13, 11+14 (fm_synth.h), so 6 a chip; OPL2 has none. A
 * bank 4-op throughout runs out here, well short of FM_VOICES. */
#define VOICES_4OP (FM_OPL3 ? 6u * FM_SYNTH_CHIPS : 0u)

static void put16(uint16_t v) { fputc(v & 0xFF, g_f); fputc(v >> 8, g_f); }
static void put32(uint32_t v) { put16((uint16_t)v); put16((uint16_t)(v >> 16)); }

static void usage(const char *me)
{
	fprintf(stderr,
		"usage: %s IN.mid [OUT.wav] [options]\n"
		"  -o, --out FILE        write the WAV here, instead of as the second file name\n"
		"  -r, --rate HZ         sample rate (default 32000, the board's)\n"
		"  -l, --loops N         extra passes from the loop point (CC111 / CC116)\n"
		"  -d, --drums MODE      rhythm (default), melodic, or none\n"
		"  -b, --bank auto|PATH  auto: <song>.fmb, else default.fmb beside the song,\n"
		"                        else built-in patches -- the chain the board's own\n"
		"                        player follows. PATH: that bank, whatever lies\n"
		"                        beside the song\n"
		"  -s, --stereo          stereo (CC10 pan, as the board plays it; the\n"
		"                        default). An OPL2-only build is always mono\n"
		"      --mono            mono: one channel, panning folded (L + R) / 2\n"
		"  -D, --no-dc-block     render without the output DC blocker (A/B)\n"
		"  -h, --help            this\n"
		"Options may come before, after or between the file names.\n"
		"This build: %u OPL chip(s), %u voices, up to %u of them 4-op (FM_SYNTH_CHIPS,\n"
		"set when built).\n",
		me, (unsigned)FM_SYNTH_CHIPS, (unsigned)FM_VOICES, (unsigned)VOICES_4OP);
}

/* '--bank auto': the song's own bank, else its folder's, else none -- the chain
 * fw/app/midi_cmds.c song_bank() follows on the board, asking for the same
 * names (fm_bank_song_path) so the two cannot drift apart. 'how' is left
 * saying which one it was, for the line we print. */
static const char *auto_bank(const char *song, char *buf, unsigned n, const char **how)
{
	static const unsigned which[2] = { FM_BANK_WANT_SIDECAR, FM_BANK_WANT_DEFAULT };
	static const char *const named[2] = { "the song's own", "the folder's" };
	FILE *f;

	for (unsigned i = 0; i < 2; i++) {
		if (fm_bank_song_path(song, which[i], buf, n) >= n)
			continue;	/* no room for the name: cannot be the one */
		f = fopen(buf, "rb");
		if (f) {
			fclose(f);
			*how = named[i];
			return buf;
		}
	}
	*how = NULL;
	return NULL;
}

int main(int argc, char **argv)
{
	static uint8_t img[4u << 20];
	static char bankbuf[1024];	/* where --bank auto builds the name it tries */
	uint32_t fs = 32000u, n = 0, tail, clipped = 0, ch = 2;
	bool dc_block = true, asked_stereo = false;
	unsigned max_active = 0, drums = FM_DRUMS_RHYTHM;
	const char *bank = NULL, *how = NULL, *in_path = NULL, *out_path = NULL;
	int drums_set = 0;
	int loops = 0, peak = 0, rc;
	size_t len;
	FILE *in;

	for (int i = 1; i < argc; i++) {
		const char *a = argv[i], *v;

		if (arg_is(a, "--help", 'h')) {
			usage(argv[0]);
			return 0;
		} else if (arg_is(a, "--stereo", 's')) {
			ch = 2;
			asked_stereo = true;
		} else if (arg_is(a, "--mono", 0)) {
			ch = 1;
			asked_stereo = false;
		} else if (arg_is(a, "--no-dc-block", 'D')) {
			dc_block = false;
		} else if (arg_is(a, "--out", 'o')) {
			v = arg_val(argc, argv, &i);
			if (!v)
				return 2;
			out_path = v;
		} else if (arg_is(a, "--rate", 'r')) {
			v = arg_val(argc, argv, &i);
			if (!v)
				return 2;
			fs = (uint32_t)atoi(v);
		} else if (arg_is(a, "--loops", 'l')) {
			v = arg_val(argc, argv, &i);
			if (!v)
				return 2;
			loops = atoi(v);
		} else if (arg_is(a, "--drums", 'd')) {
			v = arg_val(argc, argv, &i);
			if (!v)
				return 2;
			/* an unknown mode used to pass for rhythm without a word */
			if (!strcmp(v, "rhythm"))
				drums = FM_DRUMS_RHYTHM;
			else if (!strcmp(v, "melodic"))
				drums = FM_DRUMS_MELODIC;
			else if (!strcmp(v, "none"))
				drums = FM_DRUMS_NONE;
			else {
				fprintf(stderr, "%s: --drums wants rhythm, melodic or none, not %s\n",
						argv[0], v);
				return 2;
			}
			drums_set = 1;
		} else if (arg_is(a, "--bank", 'b')) {
			v = arg_val(argc, argv, &i);
			if (!v)
				return 2;
			bank = v;
		} else if (arg_is_opt(a)) {
			fprintf(stderr, "%s: unknown option %s (--help lists them)\n", argv[0], a);
			return 2;
		} else if (!in_path) {
			in_path = a;
		} else if (!out_path) {
			out_path = a;
		} else {
			fprintf(stderr, "%s: one song and one WAV, so %s is one too many\n", argv[0], a);
			return 2;
		}
	}
	if (!in_path || !out_path) {
		usage(argv[0]);
		return 2;
	}
	/* the word stands for the chain rather than for a file of that name, as it
	 * does for tools/midi_send.py --bank */
	if (bank && !strcmp(bank, "auto")) {
		bank = auto_bank(in_path, bankbuf, sizeof bankbuf, &how);
		if (!bank)
			printf("%s: no bank beside it: built-in patches\n", in_path);
	}
	in = fopen(in_path, "rb");
	if (!in) { perror(in_path); return 1; }
	len = fread(img, 1, sizeof img, in);
	fclose(in);

	fm_synth_init(&g_s, fs << 8);
	fm_synth_stereo(&g_s, ch == 2);
	fm_synth_dc_block(&g_s, dc_block);
	/* The core decides the frame width, not the flag: fm_opl_stereo() is a
	 * no-op in an OPL2-only build (FM_OPL3=0 has no panning), so honouring -s
	 * there would write ch * n samples out of an n-sample mono block, emitting
	 * the uninitialised tail of buf as audio (and counting it as peak/clipped). */
	if (ch > fm_synth_out_ch(&g_s)) {
		/* Only complain if stereo was actually asked for: it is the default
		 * now, so warning whenever the core cannot do it would scold every
		 * OPL2-only run for the flag it did not pass. */
		if (asked_stereo)
			fprintf(stderr, "%s: OPL2-only build (FM_OPL3=0) renders mono; -s ignored\n", argv[0]);
		ch = fm_synth_out_ch(&g_s);
	}
	if (bank) {
		static uint8_t bimg[16384];
		FILE *bf = fopen(bank, "rb");
		size_t blen;
		if (!bf) { perror(bank); return 1; }
		blen = fread(bimg, 1, sizeof bimg, bf);
		fclose(bf);
		rc = fm_bank_load(&g_bank, g_pool, FM_BANK_SLOTS_MAX, bimg, (uint32_t)blen);
		if (rc) {
			fprintf(stderr, "%s: not a usable bank (error %d)\n", bank, rc);
			return 1;
		}
		fm_bank_apply(&g_bank, &g_s);
		printf("%s: %u programs, %u drum notes%s%s\n", bank, g_bank.nmel, g_bank.nperc,
				how ? " -- " : "", how ? how : "");
	}
	if (drums_set || !bank)
		fm_synth_drum_mode(&g_s, drums);
	rc = fm_smf_open(&g_m, img, (uint32_t)len, fs << 8);
	if (rc) {
		fprintf(stderr, "%s: not a usable MIDI file (error %d)\n", in_path, rc);
		return 1;
	}
	fm_smf_loop(&g_m, loops);
	printf("%s: format %u, %u track(s), %s %u, %.1f s\n", in_path, g_m.format, g_m.ntrk,
			g_m.smpte ? "SMPTE ticks/s" : "ticks/quarter", (unsigned)g_m.tick_den, g_m.length_ms / 1000.0);

	g_f = fopen(out_path, "wb");
	if (!g_f) { perror(out_path); return 1; }
	fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, g_f);
	put32(16); put16(1); put16((uint16_t)ch); put32(fs); put32(fs * 2u * ch); put16((uint16_t)(2u * ch)); put16(16);
	fwrite("data\0\0\0\0", 1, 8, g_f);

	tail = 3u * fs;
	while (!fm_smf_done(&g_m) || (tail && fm_synth_active(&g_s))) {
		int16_t buf[2 * FM_BLOCK_MAX];
		unsigned a;
		if (fm_smf_done(&g_m))
			tail = tail > FM_BLOCK_MAX ? tail - FM_BLOCK_MAX : 0;
		fm_smf_render(&g_m, &g_s, buf, FM_BLOCK_MAX);
		for (unsigned i = 0; i < ch * FM_BLOCK_MAX; i++) {
			int v = abs(buf[i]);
			if (v > peak) peak = v;
			if (v >= 32767) clipped++;
			put16((uint16_t)buf[i]);
		}
		a = fm_synth_active(&g_s);
		if (a > max_active) max_active = a;
		n += FM_BLOCK_MAX;
	}
	fseek(g_f, 4, SEEK_SET); put32(36 + n * 2u * ch);
	fseek(g_f, 40, SEEK_SET); put32(n * 2u * ch);
	fclose(g_f);
	printf("wrote %s: %.2f s at %u Hz %s; %u notes, %u steals, max %u voices busy (%u chip%s: %u voices, %u if 4-op), peak %d, %u clipped, %u events skipped\n",
			out_path, n / (double)fs, fs, ch == 2 ? "stereo" : "mono", g_m.notes, g_s.steals, max_active,
			(unsigned)FM_SYNTH_CHIPS, FM_SYNTH_CHIPS > 1 ? "s" : "", (unsigned)FM_VOICES, (unsigned)VOICES_4OP,
			peak, clipped, g_m.skipped);
	return 0;
}
