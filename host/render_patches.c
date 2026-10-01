/* Host harness: play every built-in patch (or one) into a 32 kHz mono WAV.
 *
 *   render_patches OUT.wav [patch_index]
 *
 * Per patch: arpeggio C4 E4 G4 C5 (250 ms each), then a C major chord held
 * 1 s, then 1 s of release. Prints where each patch starts. Without a
 * patch index, ends with the OPL rhythm-mode drums: each alone, then a beat
 * with a bass line (6 melodic voices left).
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "fm_synth.h"

#define FS 32000u

static fm_synth_t g_s;
static FILE *g_f;
static uint32_t g_n;

static void put16(uint16_t v) { fputc(v & 0xFF, g_f); fputc(v >> 8, g_f); }
static void put32(uint32_t v) { put16((uint16_t)v); put16((uint16_t)(v >> 16)); }

static void run_ms(unsigned ms)
{
	int16_t buf[FM_BLOCK_MAX];
	uint32_t n = ms * FS / 1000u;
	while (n) {
		unsigned k = n < FM_BLOCK_MAX ? n : FM_BLOCK_MAX;
		fm_synth_render(&g_s, buf, k);
		for (unsigned i = 0; i < k; i++)
			put16((uint16_t)buf[i]);
		g_n += k;
		n -= k;
	}
}

static void play_patch(unsigned p)
{
	static const unsigned arp[] = { 60, 64, 67, 72 };
	printf("%6.2f s  %u %s\n", g_n / (double)FS, p, g_fm_patches[p].name);
	fm_synth_program(&g_s, 0, &g_fm_patches[p].p);
	for (unsigned i = 0; i < 4; i++) {
		fm_synth_note_on(&g_s, 0, arp[i], 100);
		run_ms(200);
		fm_synth_note_off(&g_s, 0, arp[i]);
		run_ms(50);
	}
	for (unsigned i = 0; i < 3; i++)
		fm_synth_note_on(&g_s, 0, arp[i], 90);
	run_ms(1000);
	fm_synth_all_off(&g_s);
	run_ms(1000);
	fm_synth_silence(&g_s);
}

static void play_drums(void)
{
	static const char *names[FM_DRUMS] = { "bass drum", "snare", "tom", "cymbal", "hi-hat" };
	/* 16ths, a bit per drum (1 << FM_DRUM_*) */
	static const uint8_t bar[16] = { 0x11, 0, 0x10, 0, 0x12, 0, 0x10, 0x01,
					 0x11, 0, 0x11, 0, 0x12, 0, 0x10, 0x02 };
	static const uint8_t bass[4] = { 36, 36, 41, 43 };

	fm_synth_rhythm(&g_s, true);
	for (unsigned d = 0; d < FM_DRUMS; d++) {
		printf("%6.2f s  drum: %s\n", g_n / (double)FS, names[d]);
		fm_synth_drum(&g_s, d, 120);
		run_ms(d == FM_DRUM_TC ? 1500 : 600);
	}
	printf("%6.2f s  beat + bass\n", g_n / (double)FS);
	fm_synth_program(&g_s, 0, &g_fm_patches[6].p);	/* bass */
	for (unsigned b = 0; b < 4; b++)
		for (unsigned s = 0; s < 16; s++) {
			for (unsigned d = 0; d < FM_DRUMS; d++)
				if (bar[s] & (1u << d))
					fm_synth_drum(&g_s, d, (s & 3u) ? 90u : 120u);
			if ((s & 3u) == 0)
				fm_synth_note_on(&g_s, 0, bass[b], 110);
			run_ms(110);
			if ((s & 3u) == 2)
				fm_synth_note_off(&g_s, 0, bass[b]);
			run_ms(15);
		}
	fm_synth_all_off(&g_s);
	run_ms(1500);
	fm_synth_rhythm(&g_s, false);
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s OUT.wav [patch_index]\n", argv[0]);
		return 2;
	}
	g_f = fopen(argv[1], "wb");
	if (!g_f) { perror(argv[1]); return 1; }
	fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, g_f);
	put32(16); put16(1); put16(1); put32(FS); put32(FS * 2); put16(2); put16(16);
	fwrite("data\0\0\0\0", 1, 8, g_f);

	fm_synth_init(&g_s, FS << 8);
	if (argc > 2)
		play_patch((unsigned)atoi(argv[2]) % g_fm_npatches);
	else {
		for (unsigned p = 0; p < g_fm_npatches; p++)
			play_patch(p);
		play_drums();
	}

	fseek(g_f, 4, SEEK_SET); put32(36 + g_n * 2);
	fseek(g_f, 40, SEEK_SET); put32(g_n * 2);
	fclose(g_f);
	printf("wrote %s: %.2f s\n", argv[1], g_n / (double)FS);
	return 0;
}
