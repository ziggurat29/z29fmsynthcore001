/* Host harness: play every built-in patch (or one) into a 32 kHz mono WAV.
 *
 *   render_patches OUT.wav [patch_index]
 *
 * Per patch: arpeggio C4 E4 G4 C5 (250 ms each), then a C major chord held
 * 1 s, then 1 s of release. Prints where each patch starts. Without a
 * patch index, ends with the OPL rhythm-mode drums: each alone, then a beat
 * with a bass line (6 melodic voices left).
 *
 *   render_patches OUT.wav midi
 *
 * The MIDI layer instead: pitch bend, vibrato (CC1), expression swell (CC11),
 * sustain pedal, and the GM drum notes 35..81 on channel 10.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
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

static void midi(uint8_t st, uint8_t d1, uint8_t d2)
{
	fm_synth_midi(&g_s, st, d1, d2);
}

static void bend_glide(int from, int to, unsigned ms)
{
	for (unsigned t = 0; t <= ms; t += 10) {
		int b = from + (to - from) * (int)t / (int)ms;
		midi(0xE0, (uint8_t)(b & 0x7F), (uint8_t)(b >> 7));
		run_ms(10);
	}
}

static void play_midi(void)
{
	static const uint8_t arp[] = { 48, 55, 60, 64, 67, 72 };

	printf("%6.2f s  lead (program 80): bend up 2, down 2, back\n", g_n / (double)FS);
	midi(0xC0, 80, 0);
	midi(0x90, 69, 110);
	run_ms(500);
	bend_glide(8192, 16383, 400);
	run_ms(300);
	bend_glide(16383, 0, 800);
	run_ms(300);
	bend_glide(0, 8192, 400);
	run_ms(300);
	printf("%6.2f s  vibrato: CC1 0 -> 127 -> 0\n", g_n / (double)FS);
	for (unsigned v = 0; v <= 127; v += 4) {
		midi(0xB0, 1, (uint8_t)v);
		run_ms(40);
	}
	run_ms(800);
	midi(0xB0, 1, 0);
	run_ms(400);
	midi(0x80, 69, 0);
	run_ms(600);

	printf("%6.2f s  strings (program 48): expression swell, then arpeggio under the pedal\n", g_n / (double)FS);
	midi(0xC1, 48, 0);
	midi(0xB1, 11, 0);
	midi(0x91, 60, 100);
	midi(0x91, 64, 100);
	midi(0x91, 67, 100);
	for (unsigned v = 0; v <= 127; v += 2) {
		midi(0xB1, 11, (uint8_t)v);
		run_ms(25);
	}
	run_ms(500);
	midi(0x81, 60, 0);
	midi(0x81, 64, 0);
	midi(0x81, 67, 0);
	run_ms(800);
	midi(0xC2, 0, 0);	/* piano family */
	midi(0xB2, 64, 127);
	for (unsigned i = 0; i < sizeof arp; i++) {
		midi(0x92, arp[i], 100);
		run_ms(180);
		midi(0x82, arp[i], 0);
	}
	run_ms(1200);
	midi(0xB2, 64, 0);
	run_ms(1500);

	printf("%6.2f s  GM drum notes 35..81 on channel 10 (rhythm mode)\n", g_n / (double)FS);
	for (unsigned n = FM_PERC_FIRST; n < FM_PERC_FIRST + FM_PERC_COUNT; n++) {
		midi(0x99, (uint8_t)n, 110);
		run_ms(300);
		midi(0x89, (uint8_t)n, 0);
	}
	run_ms(1500);
	fm_synth_reset(&g_s);
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s OUT.wav [patch_index | midi]\n", argv[0]);
		return 2;
	}
	g_f = fopen(argv[1], "wb");
	if (!g_f) { perror(argv[1]); return 1; }
	fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, g_f);
	put32(16); put16(1); put16(1); put32(FS); put32(FS * 2); put16(2); put16(16);
	fwrite("data\0\0\0\0", 1, 8, g_f);

	fm_synth_init(&g_s, FS << 8);
	if (argc > 2 && !strcmp(argv[2], "midi"))
		play_midi();
	else if (argc > 2)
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
