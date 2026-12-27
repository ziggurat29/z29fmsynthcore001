/* Host coverage render for the OPL core's wave paths (build: make -C tests waves).
 *
 *   test_opl_waves OUT.raw
 *
 * Drives every waveform (0-7) through every place op_out is reached from --
 * feedback modulator (FB 0..7), phase-modulated carrier, additive pairs, all
 * four 4-op algorithms, rhythm mode -- and writes the raw int16 stereo render
 * to OUT.raw. No checks here: the file is for `cmp` between two builds of the
 * core that must sound the same (FM_OPT_REGS=0 vs 1). An OPL2-only build
 * (FM_OPL3=0) renders its 9 channels, mono, waves 0-3 only, as the chip would.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "fm_opl.h"

#define FS_Q8 (32000u << 8)
#define BLOCK 64u

static fm_opl_t g_o;
static FILE *g_f;
static unsigned long g_frames;

static void render_ms(unsigned ms)
{
	static int16_t buf[2 * FM_BLOCK_MAX];
	unsigned n = ms * 32u;
	while (n) {
		unsigned k = n < BLOCK ? n : BLOCK;
		fm_opl_render(&g_o, buf, k);
		fwrite(buf, sizeof(int16_t), k * fm_opl_out_ch(&g_o), g_f);
		g_frames += k;
		n -= k;
	}
}

static void w(uint16_t reg, uint8_t val) { fm_opl_write(&g_o, reg, val); }

/* operator patch at slot offset off within bank b: full level, quick-ish envelope */
static void op_patch(uint16_t b, unsigned off, unsigned wave, unsigned mult, unsigned tl)
{
	w(b + 0x20 + off, (uint8_t)(0x20 | mult));	/* sustain on */
	w(b + 0x40 + off, (uint8_t)tl);
	w(b + 0x60 + off, 0xF4);			/* AR 15, DR 4 */
	w(b + 0x80 + off, 0x2A);			/* SL 2, RR 10 */
	w(b + 0xE0 + off, (uint8_t)wave);
}

static void key(uint16_t b, unsigned ch, unsigned fnum, unsigned block, bool on)
{
	w(b + 0xA0 + ch, (uint8_t)fnum);
	w(b + 0xB0 + ch, (uint8_t)((on ? 0x20u : 0u) | (block << 2) | (fnum >> 8)));
}

/* 2-op channel ch (bank 0): modulator wave wm with feedback fb, carrier wave wc,
 * connection cnt, pan both */
static void two_op(unsigned ch, unsigned wm, unsigned wc, unsigned fb, unsigned cnt)
{
	unsigned off = fm_opl_slot_off(ch, 0);
	op_patch(0, off, wm, 1, 0x10);
	op_patch(0, off + 3u, wc, 2, 0x00);
	w(0xC0 + ch, (uint8_t)(0x30 | (fb << 1) | cnt));
	key(0, ch, 0x16B, 4, true);
	render_ms(40);
	key(0, ch, 0x16B, 4, false);
	render_ms(20);
}

int main(int argc, char **argv)
{
	unsigned wm, wc, fb;

	if (argc < 2) {
		fprintf(stderr, "usage: %s OUT.raw\n", argv[0]);
		return 2;
	}
	g_f = fopen(argv[1], "wb");
	if (!g_f) { perror(argv[1]); return 1; }

	fm_opl_init(&g_o, FS_Q8);
	fm_opl_stereo(&g_o, true);
	fm_opl_dc_block(&g_o, false);
	w(0x01, 0x20);			/* WSE: waves 1-3 on the OPL2 */
	w(FM_OPL_R_NEW, 0x01);		/* NEW: OPL3 (ignored on FM_OPL3=0) */
	w(0xBD, 0xC0);			/* deep tremolo and vibrato, so the LFOs touch att/inc */

	/* every modulator wave into every carrier wave, FM then additive, the
	 * feedback depth walking 0..7 with the pair: 64 pairs x 2 connections */
	for (wm = 0; wm < 8; wm++)
		for (wc = 0; wc < 8; wc++) {
			fb = (wm * 8u + wc) & 7u;
			two_op(wm % 6u, wm, wc, fb, 0);
			two_op((wm + 1u) % 6u, wm, wc, 7u - fb, 1);
		}

#if FM_OPL3
	/* 4-op pairs: channel 0+3, each algorithm, waves spread over the four
	 * operators so that every one sees wave 4/5 and 6/7 somewhere */
	for (unsigned alg = 0; alg < 4; alg++)
		for (unsigned base = 0; base < 8; base += 2) {
			op_patch(0, fm_opl_slot_off(0, 0), (base + 0u) & 7u, 1, 0x08);
			op_patch(0, fm_opl_slot_off(0, 1), (base + 1u) & 7u, 1, 0x08);
			op_patch(0, fm_opl_slot_off(3, 0), (base + 4u) & 7u, 2, 0x08);
			op_patch(0, fm_opl_slot_off(3, 1), (base + 5u) & 7u, 1, 0x00);
			w(FM_OPL_R_4OP, 0x01);
			w(0xC0, (uint8_t)(0x30 | (6u << 1) | (alg & 1u)));
			w(0xC3, (uint8_t)(0x30 | ((alg >> 1) & 1u)));
			key(0, 0, 0x1C9, 3, true);
			render_ms(40);
			key(0, 0, 0x1C9, 3, false);
			render_ms(20);
		}
	w(FM_OPL_R_4OP, 0x00);

	/* second bank, panned one side each way, waves 4..7 on both operators */
	for (wm = 4; wm < 8; wm++) {
		unsigned ch = 9u + (wm - 4u), off = fm_opl_slot_off(ch, 0);
		op_patch(FM_OPL_BANK1, off, wm, 1, 0x10);
		op_patch(FM_OPL_BANK1, off + 3u, wm ^ 1u, 1, 0x00);
		w(FM_OPL_BANK1 + 0xC0 + (ch - 9u), (uint8_t)((wm & 1u ? 0x10 : 0x20) | (3u << 1)));
		key(FM_OPL_BANK1, ch - 9u, 0x16B, 4, true);
		render_ms(40);
		key(FM_OPL_BANK1, ch - 9u, 0x16B, 4, false);
		render_ms(20);
	}
#endif

	/* rhythm mode: the four percussion slots on channels 7 and 8 with waves
	 * 2..5, bass drum (channel 6) with 1 -> 0 */
	for (unsigned k = 0; k < 4; k++) {
		unsigned c = 7u + (k >> 1);
		op_patch(0, fm_opl_slot_off(c, k & 1u), 2u + k, 1, 0x00);
	}
	op_patch(0, fm_opl_slot_off(6, 0), 1, 1, 0x08);
	op_patch(0, fm_opl_slot_off(6, 1), 0, 1, 0x00);
	w(0xC6, 0x30 | (5u << 1));
	w(0xC7, 0x30);
	w(0xC8, 0x30);
	key(0, 6, 0x100, 3, false);
	key(0, 7, 0x120, 3, false);
	key(0, 8, 0x140, 3, false);
	w(0xBD, 0xE0 | 0x1F);		/* rhythm on, all five keyed */
	render_ms(60);
	w(0xBD, 0xE0);
	render_ms(40);
	w(0xBD, 0xC0);

	render_ms(200);			/* release tails */
	fclose(g_f);
	printf("%s: %lu frames x %u ch (FM_OPL3=%d FM_OPT_REGS=%d)\n", argv[1], g_frames,
			fm_opl_out_ch(&g_o), FM_OPL3, FM_OPT_REGS);
	return 0;
}
