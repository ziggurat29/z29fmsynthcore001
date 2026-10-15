/* Host harness: render a Standard MIDI File through the MIDI synth to WAV.
 *
 *   mid_render IN.mid OUT.wav [-r rate_hz] [-l loops] [-d rhythm|melodic|none] [-b bank.fmb] [-s] [-D]
 *
 * Rate defaults to 32000 (the board's). Loops: extra passes from the loop
 * point (CC111 / CC116) or the start. Drums: channel 10 through OPL rhythm
 * mode (default), with the bank's percussion, or as an ordinary channel. Bank:
 * an FMBK file (fm_bank.h; tools/learn_bank.py); its flags choose the drum
 * mode unless -d is given. Writes 16-bit mono, or with -s stereo (CC10 pan,
 * as the board plays it), renders up to 3 s past the end (release tails),
 * prints voice statistics (peak and clipped cover both channels' samples).
 * The output DC blocker is on, as on the board; -D renders without it (A/B).
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "fm_smf.h"
#include "fm_bank.h"

static fm_synth_t g_s;
static fm_smf_t g_m;
static fm_bank_store_t g_bank;
static fm_instr_t g_pool[FM_BANK_MAX];
static FILE *g_f;

static void put16(uint16_t v) { fputc(v & 0xFF, g_f); fputc(v >> 8, g_f); }
static void put32(uint32_t v) { put16((uint16_t)v); put16((uint16_t)(v >> 16)); }

int main(int argc, char **argv)
{
	static uint8_t img[4u << 20];
	uint32_t fs = 32000u, n = 0, tail, clipped = 0, ch = 1;
	bool dc_block = true;
	unsigned max_active = 0, drums = FM_DRUMS_RHYTHM;
	const char *bank = NULL;
	int drums_set = 0;
	int loops = 0, peak = 0, rc;
	size_t len;
	FILE *in;

	if (argc < 3) {
		fprintf(stderr, "usage: %s IN.mid OUT.wav [-r rate_hz] [-l loops] [-d rhythm|melodic|none] [-b bank.fmb] [-s] [-D]\n",
				argv[0]);
		return 2;
	}
	for (int i = 3; i < argc; i += 2) {
		if (!strcmp(argv[i], "-s")) {
			ch = 2;
			i--;
		} else if (!strcmp(argv[i], "-D")) {
			dc_block = false;
			i--;
		} else if (i + 1 >= argc) {
			fprintf(stderr, "option %s needs a value\n", argv[i]);
			return 2;
		} else if (!strcmp(argv[i], "-r"))
			fs = (uint32_t)atoi(argv[i + 1]);
		else if (!strcmp(argv[i], "-l"))
			loops = atoi(argv[i + 1]);
		else if (!strcmp(argv[i], "-d")) {
			drums = !strcmp(argv[i + 1], "none") ? FM_DRUMS_NONE
				: !strcmp(argv[i + 1], "melodic") ? FM_DRUMS_MELODIC : FM_DRUMS_RHYTHM;
			drums_set = 1;
		} else if (!strcmp(argv[i], "-b"))
			bank = argv[i + 1];
		else {
			fprintf(stderr, "unknown option %s\n", argv[i]);
			return 2;
		}
	}
	in = fopen(argv[1], "rb");
	if (!in) { perror(argv[1]); return 1; }
	len = fread(img, 1, sizeof img, in);
	fclose(in);

	fm_synth_init(&g_s, fs << 8);
	fm_opl_stereo(&g_s.opl, ch == 2);
	fm_opl_dc_block(&g_s.opl, dc_block);
	/* The core decides the frame width, not the flag: fm_opl_stereo() is a
	 * no-op in an OPL2-only build (FM_OPL3=0 has no panning), so honouring -s
	 * there would write ch * n samples out of an n-sample mono block, emitting
	 * the uninitialised tail of buf as audio (and counting it as peak/clipped). */
	if (ch > fm_opl_out_ch(&g_s.opl)) {
		fprintf(stderr, "%s: OPL2-only build (FM_OPL3=0) renders mono; -s ignored\n", argv[0]);
		ch = fm_opl_out_ch(&g_s.opl);
	}
	if (bank) {
		static uint8_t bimg[16384];
		FILE *bf = fopen(bank, "rb");
		size_t blen;
		if (!bf) { perror(bank); return 1; }
		blen = fread(bimg, 1, sizeof bimg, bf);
		fclose(bf);
		rc = fm_bank_load(&g_bank, g_pool, FM_BANK_MAX, bimg, (uint32_t)blen);
		if (rc) {
			fprintf(stderr, "%s: not a usable bank (error %d)\n", bank, rc);
			return 1;
		}
		fm_bank_apply(&g_bank, &g_s);
		printf("%s: %u programs, %u drum notes\n", bank, g_bank.nmel, g_bank.nperc);
	}
	if (drums_set || !bank)
		fm_synth_drum_mode(&g_s, drums);
	rc = fm_smf_open(&g_m, img, (uint32_t)len, fs << 8);
	if (rc) {
		fprintf(stderr, "%s: not a usable MIDI file (error %d)\n", argv[1], rc);
		return 1;
	}
	fm_smf_loop(&g_m, loops);
	printf("%s: format %u, %u track(s), %s %u, %.1f s\n", argv[1], g_m.format, g_m.ntrk,
			g_m.smpte ? "SMPTE ticks/s" : "ticks/quarter", (unsigned)g_m.tick_den, g_m.length_ms / 1000.0);

	g_f = fopen(argv[2], "wb");
	if (!g_f) { perror(argv[2]); return 1; }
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
	printf("wrote %s: %.2f s at %u Hz %s; %u notes, %u steals, max %u voices busy, peak %d, %u clipped, %u events skipped\n",
			argv[2], n / (double)fs, fs, ch == 2 ? "stereo" : "mono", g_m.notes, g_s.steals, max_active, peak, clipped, g_m.skipped);
	return 0;
}
