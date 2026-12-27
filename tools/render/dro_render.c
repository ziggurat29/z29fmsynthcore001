/* Host harness: render a DOSBox .DRO capture through the OPL core to WAV.
 *
 *   dro_render IN.dro OUT.wav [-r|--rate HZ] [-s|--stereo] [-D|--no-dc-block]
 *
 * rate defaults to 44100 (DOSBox's WAV capture rate, for side-by-side
 * comparison; the board runs at 32000). Writes 16-bit stereo (OPL3 panning,
 * as the board plays it), or with --mono one channel with that panning folded
 * to (L + R) / 2 -- which is what DOSBox's own capture is, so --mono is the
 * form to compare against it (tools/dro_compare.py). An OPL2-only build
 * (FM_OPL3=0) cannot pan and is always mono. Renders 2 s past the
 * end of the capture (release tails). The output DC blocker is on, as on the
 * board; --no-dc-block renders without it (A/B against the raw chip sum, or
 * DOSBox).
 *
 * Every option also has the one-letter spelling it has always had, and may now
 * come before, after or between the file names (hostargs.h). A bare number
 * still works as a third file name for the rate, which is how
 * tools/ovs_audition.py's recipe asks for one.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "fm_dro.h"
#include "hostargs.h"

static fm_opl_t g_o;
static fm_dro_t g_d;
static FILE *g_f;

static void put16(uint16_t v) { fputc(v & 0xFF, g_f); fputc(v >> 8, g_f); }
static void put32(uint32_t v) { put16((uint16_t)v); put16((uint16_t)(v >> 16)); }

static void usage(const char *me)
{
	fprintf(stderr,
		"usage: %s IN.dro [OUT.wav] [options]\n"
		"  -o, --out FILE     write the WAV here, instead of as the second file name\n"
		"  -r, --rate HZ      sample rate (default 44100, DOSBox's capture rate;\n"
		"                     the board runs at 32000). A bare number works too\n"
		"  -s, --stereo       stereo (OPL3 panning, as the board plays it;\n"
		"                     the default, and all an OPL2 capture can give is\n"
		"                     L = R). An OPL2-only build is always mono\n"
		"      --mono         mono: one channel, OPL3 panning folded (L + R) / 2.\n"
		"                     Use it to compare against DOSBox (dro_compare.py)\n"
		"  -D, --no-dc-block  render without the output DC blocker (A/B)\n"
		"  -h, --help         this\n"
		"Options may come before, after or between the file names.\n", me);
}

int main(int argc, char **argv)
{
	static uint8_t img[4u << 20];
	uint32_t fs = 44100u, n = 0, tail, ch = 2;
	bool dc_block = true, asked_stereo = false;
	const char *in_path = NULL, *out_path = NULL;
	size_t len;
	FILE *in;
	int rc;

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
		} else if (arg_is_opt(a)) {
			fprintf(stderr, "%s: unknown option %s (--help lists them)\n", argv[0], a);
			return 2;
		} else if (a[0] >= '0' && a[0] <= '9') {
			fs = (uint32_t)atoi(a);	/* the rate as a bare number, from of old */
		} else if (!in_path) {
			in_path = a;
		} else if (!out_path) {
			out_path = a;
		} else {
			fprintf(stderr, "%s: one capture and one WAV, so %s is one too many\n", argv[0], a);
			return 2;
		}
	}
	if (!in_path || !out_path) {
		usage(argv[0]);
		return 2;
	}
	in = fopen(in_path, "rb");
	if (!in) { perror(in_path); return 1; }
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
		/* Only complain if stereo was actually asked for: it is the default
		 * now, so warning whenever the core cannot do it would scold every
		 * OPL2-only run for the flag it did not pass. */
		if (asked_stereo)
			fprintf(stderr, "%s: OPL2-only build (FM_OPL3=0) renders mono; -s ignored\n", argv[0]);
		ch = fm_opl_out_ch(&g_o);
	}
	rc = fm_dro_open(&g_d, img, (uint32_t)len, fs << 8);
	if (rc) {
		fprintf(stderr, "%s: not a usable DRO v2 (error %d)\n", in_path, rc);
		return 1;
	}
	printf("%s: hardware %u, %u pairs, %u ms\n", in_path, g_d.hw, g_d.npairs, g_d.length_ms);

	g_f = fopen(out_path, "wb");
	if (!g_f) { perror(out_path); return 1; }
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
	printf("wrote %s: %.2f s at %u Hz %s, DC blocker %s, %u writes skipped\n", out_path,
			n / (double)fs, fs, ch == 2 ? "stereo" : "mono", dc_block ? "on" : "off", g_d.skipped);
	return 0;
}
