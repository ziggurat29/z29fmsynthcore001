/* Host harness: render a DOSBox .DRO capture through the OPL core to WAV.
 *
 *   dro_render IN.dro OUT.wav [rate_hz] [-r rate_hz] [-s] [-D]
 *
 * rate defaults to 44100 (DOSBox's WAV capture rate, for side-by-side
 * comparison; the board runs at 32000). Writes 16-bit mono, or with -s
 * stereo (OPL3 panning, as the board plays it), and renders 2 s past the
 * end of the capture (release tails). The output DC blocker is on, as on the
 * board; -D renders without it (A/B against the raw chip sum, or DOSBox).
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "fm_dro.h"

static fm_opl_t g_o;
static fm_dro_t g_d;
static FILE *g_f;

static void put16(uint16_t v) { fputc(v & 0xFF, g_f); fputc(v >> 8, g_f); }
static void put32(uint32_t v) { put16((uint16_t)v); put16((uint16_t)(v >> 16)); }

int main(int argc, char **argv)
{
	static uint8_t img[4u << 20];
	uint32_t fs = 44100u, n = 0, tail, ch = 1;
	bool dc_block = true;
	size_t len;
	FILE *in;
	int rc;

	if (argc < 3) {
		fprintf(stderr, "usage: %s IN.dro OUT.wav [rate_hz] [-r rate_hz] [-s] [-D]\n", argv[0]);
		return 2;
	}
	for (int i = 3; i < argc; i++) {
		if (!strcmp(argv[i], "-s"))
			ch = 2;
		else if (!strcmp(argv[i], "-D"))
			dc_block = false;
		else if (!strcmp(argv[i], "-r") && i + 1 < argc)
			fs = (uint32_t)atoi(argv[++i]);
		else if (argv[i][0] >= '0' && argv[i][0] <= '9')
			fs = (uint32_t)atoi(argv[i]);
		else {
			fprintf(stderr, "unknown option %s\n", argv[i]);
			return 2;
		}
	}
	in = fopen(argv[1], "rb");
	if (!in) { perror(argv[1]); return 1; }
	len = fread(img, 1, sizeof img, in);
	fclose(in);

	fm_opl_init(&g_o, fs << 8);
	fm_opl_stereo(&g_o, ch == 2);
	fm_opl_dc_block(&g_o, dc_block);
	/* The core decides the frame width, not the flag: fm_opl_stereo() is a
	 * no-op in an OPL2-only build (FM_OPL3=0 has no panning), so honouring -s
	 * there would write ch * n samples out of an n-sample mono block, emitting
	 * the uninitialised tail of buf as audio. */
	if (ch > fm_opl_out_ch(&g_o)) {
		fprintf(stderr, "%s: OPL2-only build (FM_OPL3=0) renders mono; -s ignored\n", argv[0]);
		ch = fm_opl_out_ch(&g_o);
	}
	rc = fm_dro_open(&g_d, img, (uint32_t)len, fs << 8);
	if (rc) {
		fprintf(stderr, "%s: not a usable DRO v2 (error %d)\n", argv[1], rc);
		return 1;
	}
	printf("%s: hardware %u, %u pairs, %u ms\n", argv[1], g_d.hw, g_d.npairs, g_d.length_ms);

	g_f = fopen(argv[2], "wb");
	if (!g_f) { perror(argv[2]); return 1; }
	fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, g_f);
	put32(16); put16(1); put16((uint16_t)ch); put32(fs); put32(fs * 2u * ch); put16((uint16_t)(2u * ch)); put16(16);
	fwrite("data\0\0\0\0", 1, 8, g_f);

	tail = 2u * fs;
	while (!fm_dro_done(&g_d) || tail) {
		int16_t buf[2 * FM_BLOCK_MAX];
		if (fm_dro_done(&g_d))
			tail = tail > FM_BLOCK_MAX ? tail - FM_BLOCK_MAX : 0;
		fm_dro_render(&g_d, &g_o, buf, FM_BLOCK_MAX);
		for (unsigned i = 0; i < ch * FM_BLOCK_MAX; i++)
			put16((uint16_t)buf[i]);
		n += FM_BLOCK_MAX;
	}
	fseek(g_f, 4, SEEK_SET); put32(36 + n * 2u * ch);
	fseek(g_f, 40, SEEK_SET); put32(n * 2u * ch);
	fclose(g_f);
	printf("wrote %s: %.2f s at %u Hz %s, DC blocker %s, %u writes skipped\n", argv[2],
			n / (double)fs, fs, ch == 2 ? "stereo" : "mono", dc_block ? "on" : "off", g_d.skipped);
	return 0;
}
