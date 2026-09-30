/* Host harness: render a single FM operator to a 16-bit mono WAV.
 *
 *   render_wav OUT.wav [freq_hz=440] [seconds=1] [atten=0]
 *
 * WAV header rate is 35156 (integer); true Fs is 35156.25 -> 7 ppm pitch skew
 * on playback, inaudible.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "fm_op.h"

#define FS_INT (FM_CLOCK_HZ / FM_CLOCK_DIV)

static void put16(FILE *f, uint16_t v) { fputc(v & 0xFF, f); fputc(v >> 8, f); }
static void put32(FILE *f, uint32_t v) { put16(f, (uint16_t)v); put16(f, (uint16_t)(v >> 16)); }

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s OUT.wav [freq_hz] [seconds] [atten]\n", argv[0]);
		return 2;
	}
	double freq = argc > 2 ? atof(argv[2]) : 440.0;
	double secs = argc > 3 ? atof(argv[3]) : 1.0;
	unsigned atten = argc > 4 ? (unsigned)atoi(argv[4]) : 0u;

	uint32_t n = (uint32_t)(secs * FM_CLOCK_HZ / FM_CLOCK_DIV + 0.5);
	fm_op_t op = { 0, fm_phase_inc_q8((uint32_t)(freq * 256.0 + 0.5)), (uint16_t)atten };

	FILE *f = fopen(argv[1], "wb");
	if (!f) { perror(argv[1]); return 1; }
	fwrite("RIFF", 1, 4, f); put32(f, 36 + n * 2);
	fwrite("WAVEfmt ", 1, 8, f); put32(f, 16);
	put16(f, 1); put16(f, 1);                 /* PCM, mono */
	put32(f, FS_INT); put32(f, FS_INT * 2);
	put16(f, 2); put16(f, 16);
	fwrite("data", 1, 4, f); put32(f, n * 2);

	for (uint32_t i = 0; i < n; ++i) {
		int32_t s = fm_op_step(&op, 0) * 16;      /* 13-bit -> 16-bit */
		if (s > 32767) s = 32767;
		if (s < -32768) s = -32768;
		put16(f, (uint16_t)(int16_t)s);
	}
	fclose(f);
	printf("wrote %s: %u samples @ %u Hz, %.3f Hz, atten %u\n",
	       argv[1], n, FS_INT, freq, atten);
	return 0;
}
