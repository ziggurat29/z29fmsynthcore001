/* Host unit tests for the envelope and the polyphonic synth (make -C host test). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fm_env.h"
#include "fm_op.h"
#include "fm_synth.h"
#include "fm_dro.h"

#define FS 32000u
#define FS_Q8 (FS << 8)

static int g_fail;
#define CHECK(cond, ...) do { if (!(cond)) { g_fail = 1; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static double rel_err(double got, double want) { return fabs(got - want) / want; }

/* release 0 -> -96 dB and attack -96 dB -> 0 against the YM3812 tables */
static void test_env_times(void)
{
	static const unsigned rates[] = { 4, 16, 32, 44, 52 };
	for (unsigned i = 0; i < sizeof rates / sizeof rates[0]; i++) {
		unsigned r = rates[i];
		double t_dec = 39280.64 / (1u << ((r >> 2) - 1)), t_att = 2826.24 / (1u << ((r >> 2) - 1));
		fm_env_t e;
		unsigned long n;

		memset(&e, 0, sizeof e);
		fm_env_setup(&e, FS_Q8, (uint8_t)r, 0, (uint8_t)r, 0, true);
		e.level = 0;
		fm_env_enter(&e, FM_EG_RELEASE);
		for (n = 0; e.stage != FM_EG_OFF && n < 100ul * FS; n++)
			(void)fm_env_step(&e);
		double ms = n * 1000.0 / FS;
		printf("  rate %2u release %9.2f ms (want %9.2f)", r, ms, t_dec);
		CHECK(rel_err(ms, t_dec) < 0.03, "release rate %u: %.2f ms", r, ms);

		e.level = FM_EG_MAX << 16;
		fm_env_key_on(&e);
		for (n = 0; e.stage == FM_EG_ATTACK && n < 100ul * FS; n++)
			(void)fm_env_step(&e);
		ms = n * 1000.0 / FS;
		printf("  attack %8.2f ms (want %8.2f)\n", ms, t_att);
		CHECK(rel_err(ms, t_att) < 0.10 || fabs(ms - t_att) < 0.1, "attack rate %u: %.2f ms", r, ms);

		/* the synth advances envelopes FM_EG_SUB samples at a time: same times */
		e.level = 0;
		fm_env_enter(&e, FM_EG_RELEASE);
		for (n = 0; e.stage != FM_EG_OFF && n < 100ul * FS; n += FM_EG_SUB)
			(void)fm_env_advance(&e, FM_EG_SUB);
		CHECK(rel_err(n * 1000.0 / FS, t_dec) < 0.03, "release x%u rate %u: %.2f ms", FM_EG_SUB, r, n * 1000.0 / FS);
		e.level = FM_EG_MAX << 16;
		fm_env_key_on(&e);
		for (n = 0; e.stage == FM_EG_ATTACK && n < 100ul * FS; n += FM_EG_SUB)
			(void)fm_env_advance(&e, FM_EG_SUB);
		ms = n * 1000.0 / FS;
		CHECK(rel_err(ms, t_att) < 0.15 || fabs(ms - t_att) < 0.5, "attack x%u rate %u: %.2f ms", FM_EG_SUB, r, ms);
	}
	/* AR 15 is instant, AR 0 never starts */
	fm_env_t e;
	memset(&e, 0, sizeof e);
	fm_env_setup(&e, FS_Q8, 60, 0, 60, 0, true);
	e.level = FM_EG_MAX << 16;
	fm_env_key_on(&e);
	CHECK(fm_env_step(&e) == 0, "AR 15 not instant");
	fm_env_setup(&e, FS_Q8, 0, 0, 60, 0, true);
	e.level = FM_EG_MAX << 16;
	fm_env_key_on(&e);
	for (int i = 0; i < 1000; i++)
		(void)fm_env_step(&e);
	CHECK(e.level == (FM_EG_MAX << 16), "AR 0 moved");
}

static void test_env_sustain(void)
{
	fm_env_t e;
	memset(&e, 0, sizeof e);
	/* SL 4 = 12 dB = 64 units; hold */
	fm_env_setup(&e, FS_Q8, 60, 40, 40, 4, true);
	e.level = FM_EG_MAX << 16;
	fm_env_key_on(&e);
	for (unsigned i = 0; i < FS; i++)
		(void)fm_env_step(&e);
	CHECK(e.stage == FM_EG_SUSTAIN && (e.level >> 16) == 64, "hold: stage %u level %u", e.stage, e.level >> 16);
	/* no hold: goes on decaying at RR while keyed */
	fm_env_setup(&e, FS_Q8, 60, 40, 40, 4, false);
	fm_env_key_on(&e);
	for (unsigned i = 0; i < 2 * FS; i++)
		(void)fm_env_step(&e);
	CHECK(e.stage == FM_EG_OFF, "percussive: stage %u level %u", e.stage, e.level >> 16);
}

static void test_note_freq(void)
{
	CHECK(fm_note_freq_q8(69) == 440u * 256u, "A4 %u", fm_note_freq_q8(69));
	CHECK(fm_note_freq_q8(57) == 220u * 256u, "A3 %u", fm_note_freq_q8(57));
	double c4 = fm_note_freq_q8(60) / 256.0;
	CHECK(fabs(c4 - 261.6256) < 0.01, "C4 %.4f", c4);
}

/* pitch of a rendered note by rising zero crossings */
static double pitch(const int16_t *x, unsigned n)
{
	double t0 = -1, t1 = 0;
	int cnt = 0;
	for (unsigned i = 1; i < n; i++)
		if (x[i - 1] < 0 && x[i] >= 0) {
			double t = (i - 1) + (double)-x[i - 1] / (double)(x[i] - x[i - 1]);
			if (t0 < 0) t0 = t; else { t1 = t; cnt++; }
		}
	return cnt ? cnt * (double)FS / (t1 - t0) : 0;
}

static fm_synth_t g_s;

static void render(int16_t *buf, unsigned n)
{
	for (unsigned i = 0; i < n; i += FM_BLOCK_MAX)
		fm_synth_render(&g_s, buf + i, n - i < FM_BLOCK_MAX ? n - i : FM_BLOCK_MAX);
}

static void test_voice(void)
{
	static int16_t buf[FS];
	int peak = 0;

	fm_synth_init(&g_s, FS_Q8);
	fm_synth_note_on(&g_s, 0, 69, 127);	/* patch 0 = sine */
	render(buf, FS / 2);
	for (unsigned i = FS / 4; i < FS / 2; i++)
		if (abs(buf[i]) > peak) peak = abs(buf[i]);
	double f = pitch(buf + FS / 4, FS / 4);
	printf("  sine A4: %.3f Hz, peak %d\n", f, peak);
	CHECK(fabs(f - 440.0) < 0.5, "pitch %.3f", f);
	CHECK(peak > 7000 && peak <= 8192, "peak %d", peak);	/* full carrier << FM_MIX_SHIFT */

	fm_synth_note_off(&g_s, 0, 69);
	render(buf, FS / 10);
	CHECK(fm_synth_active(&g_s) == 0, "sine still active 100 ms after note off");

	/* velocity 64: 63 steps * 0.25 dB = 15.75 dB lower */
	fm_synth_note_on(&g_s, 0, 69, 64);
	render(buf, FS / 2);
	int p2 = 0;
	for (unsigned i = FS / 4; i < FS / 2; i++)
		if (abs(buf[i]) > p2) p2 = abs(buf[i]);
	double db = 20.0 * log10((double)p2 / peak);
	printf("  velocity 64: %.2f dB\n", db);
	CHECK(fabs(db + 15.75) < 0.6, "velocity %.2f dB", db);
	fm_synth_silence(&g_s);
}

static void test_alloc(void)
{
	static int16_t buf[FM_BLOCK_MAX];
	fm_synth_init(&g_s, FS_Q8);
	fm_synth_program(&g_s, 0, &g_fm_patches[2].p);	/* organ: sustains */
	for (unsigned i = 0; i < FM_VOICES + 2; i++)
		fm_synth_note_on(&g_s, 0, 48 + i, 100);
	render(buf, FM_BLOCK_MAX);
	CHECK(fm_synth_active(&g_s) == FM_VOICES, "active %u", fm_synth_active(&g_s));
	CHECK(g_s.steals == 2, "steals %u", g_s.steals);
	/* the two oldest notes (48, 49) were stolen */
	for (unsigned i = 0; i < FM_VOICES; i++)
		CHECK(g_s.v[i].note >= 50, "voice %u still note %u", i, g_s.v[i].note);
	/* retrigger of a sounding note reuses its voice */
	fm_synth_note_on(&g_s, 0, 55, 100);
	CHECK(g_s.steals == 2, "retrigger stole");
	fm_synth_all_off(&g_s);
	for (int k = 0; k < 100; k++)
		render(buf, FM_BLOCK_MAX);
	CHECK(fm_synth_active(&g_s) == 0, "organ not released");
}

/* every built-in patch sounds and ends */
static void test_patches(void)
{
	static int16_t buf[FS];
	for (unsigned p = 0; p < g_fm_npatches; p++) {
		int peak = 0;
		fm_synth_init(&g_s, FS_Q8);
		fm_synth_program(&g_s, 0, &g_fm_patches[p].p);
		fm_synth_note_on(&g_s, 0, 60, 100);
		render(buf, FS / 2);
		for (unsigned i = 0; i < FS / 2; i++)
			if (abs(buf[i]) > peak) peak = abs(buf[i]);
		fm_synth_note_off(&g_s, 0, 60);
		unsigned ms = 0;
		while (fm_synth_active(&g_s) && ms < 20000) {
			render(buf, FS / 100);
			ms += 10;
		}
		printf("  %-8s peak %5d, silent %5u ms after note off\n", g_fm_patches[p].name, peak, ms);
		CHECK(peak > 1000, "%s silent", g_fm_patches[p].name);
		CHECK(ms < 20000, "%s never ends", g_fm_patches[p].name);
	}
}

static int peak_of(const int16_t *x, unsigned n)
{
	int p = 0;
	for (unsigned i = 0; i < n; i++)
		if (abs(x[i]) > p) p = abs(x[i]);
	return p;
}

static void render_opl(fm_opl_t *o, int16_t *buf, unsigned n)
{
	for (unsigned i = 0; i < n; i += FM_BLOCK_MAX)
		fm_opl_render(o, buf + i, n - i < FM_BLOCK_MAX ? n - i : FM_BLOCK_MAX);
}

/* sine on channel 4 straight from registers, as a game would */
static void opl_sine(fm_opl_t *o, unsigned fnum, unsigned block, unsigned ksltl)
{
	unsigned m = fm_opl_slot_off(4, 0), c = fm_opl_slot_off(4, 1);
	fm_opl_write(o, 0x20 + m, 0x21);	/* EGT, MULT 1 */
	fm_opl_write(o, 0x20 + c, 0x21);
	fm_opl_write(o, 0x40 + m, 0x3F);	/* modulator silent */
	fm_opl_write(o, 0x40 + c, ksltl);
	fm_opl_write(o, 0x60 + m, 0xF0);
	fm_opl_write(o, 0x60 + c, 0xF0);
	fm_opl_write(o, 0x80 + m, 0x0F);
	fm_opl_write(o, 0x80 + c, 0x0F);
	fm_opl_write(o, 0xC4, 0x00);
	fm_opl_write(o, 0xA4, fnum & 0xFFu);
	fm_opl_write(o, 0xB4, 0x20u | (block << 2) | (fnum >> 8));
}

static fm_opl_t g_o;

static void test_opl_regs(void)
{
	static int16_t buf[FS / 2];

	/* F-number 580, block 4: 580 * 49716 / 2^16 = 439.99 Hz */
	fm_opl_init(&g_o, FS_Q8);
	CHECK(fm_opl_slot_off(0, 0) == 0x00 && fm_opl_slot_off(0, 1) == 0x03 && fm_opl_slot_off(8, 1) == 0x15,
			"slot offsets");
	opl_sine(&g_o, 580, 4, 0x00);
	render_opl(&g_o, buf, FS / 2);
	double f = pitch(buf + FS / 4, FS / 4), want = 580.0 * 49716.0 / 65536.0;
	int pk = peak_of(buf + FS / 4, FS / 4);
	printf("  fnum 580 block 4: %.3f Hz (want %.3f), peak %d\n", f, want, pk);
	CHECK(fabs(f - want) < 0.3, "register pitch %.3f", f);
	CHECK(fm_opl_sounding(&g_o, 4), "channel 4 not sounding");

	/* TL 16 = 12 dB down */
	fm_opl_write(&g_o, 0x40 + fm_opl_slot_off(4, 1), 16);
	render_opl(&g_o, buf, FS / 4);
	double db = 20.0 * log10((double)peak_of(buf + FS / 8, FS / 8) / pk);
	printf("  TL 16: %.2f dB\n", db);
	CHECK(fabs(db + 12.0) < 0.3, "TL 16 gave %.2f dB", db);

	/* KSL 3 (6 dB/oct) at block 7, F-number top bits 15: 64 * 0.75 - 8 * ... = 4 * 64 - 32 = 224 units = 42 dB */
	fm_opl_init(&g_o, FS_Q8);
	opl_sine(&g_o, 0x3C0, 3, 0x00);
	render_opl(&g_o, buf, FS / 8);
	int p0 = peak_of(buf + FS / 16, FS / 16);
	fm_opl_init(&g_o, FS_Q8);
	opl_sine(&g_o, 0x3C0, 3, 0xC0);
	render_opl(&g_o, buf, FS / 8);
	db = 20.0 * log10((double)peak_of(buf + FS / 16, FS / 16) / p0);
	/* rom[15] = 64 -> 256 - (8 - 3) * 32 = 96 units (0.1875 dB) = 18 dB */
	printf("  KSL 3, block 3, fnum 0x3C0: %.2f dB (want -18)\n", db);
	CHECK(fabs(db + 18.0) < 0.5, "KSL %.2f dB", db);

	/* key off: releases (RR 15) and stops sounding */
	fm_opl_write(&g_o, 0xB4, 0x00);
	render_opl(&g_o, buf, FS / 10);
	CHECK(!fm_opl_sounding(&g_o, 4), "still sounding after key off");
	CHECK(peak_of(buf + FS / 20, FS / 20) == 0, "output after key off");

	/* the same key-on renders the same samples (phase reset at key on) */
	static int16_t a[2048], b[2048];
	fm_opl_init(&g_o, FS_Q8);
	opl_sine(&g_o, 580, 4, 0x00);
	render_opl(&g_o, a, 2048);
	fm_opl_write(&g_o, 0xB4, 0x00);
	render_opl(&g_o, buf, FS / 10);	/* release to silence */
	fm_opl_write(&g_o, 0xB4, 0x20u | (4u << 2) | (580u >> 8));
	render_opl(&g_o, b, 2048);
	CHECK(!memcmp(a, b, sizeof a), "retrigger differs");

	/* F-number for a frequency: best resolution */
	unsigned blk, fn;
	fm_opl_freq_to_fnum(440u << 8, &blk, &fn);
	CHECK(blk == 4 && fn == 580, "440 Hz -> block %u fnum %u", blk, fn);
}

/* crossings per second of the sign: tonal sounds are low, noise is high and irregular */
static double crossings(const int16_t *x, unsigned n)
{
	unsigned c = 0;
	for (unsigned i = 1; i < n; i++)
		c += (x[i - 1] < 0) != (x[i] < 0);
	return c * (double)FS / n;
}

static void test_rhythm(void)
{
	static int16_t buf[FS];
	static const char *names[FM_DRUMS] = { "bass drum", "snare", "tom", "cymbal", "hi-hat" };
	double xr[FM_DRUMS];

	for (unsigned d = 0; d < FM_DRUMS; d++) {
		fm_synth_init(&g_s, FS_Q8);
		fm_synth_rhythm(&g_s, true);
		fm_synth_drum(&g_s, d, 127);
		render(buf, FS / 20);
		int pk = peak_of(buf, FS / 20);
		xr[d] = crossings(buf, FS / 20);
		unsigned ms = 50;
		while (fm_synth_active(&g_s) && ms < 5000) {
			render(buf, FS / 100);
			ms += 10;
		}
		printf("  %-9s peak %5d, %6.0f crossings/s, silent after %4u ms\n", names[d], pk, xr[d], ms);
		CHECK(pk > 1000, "%s silent", names[d]);
		CHECK(ms < 5000, "%s never ends", names[d]);
	}
	CHECK(xr[FM_DRUM_SD] > 3 * xr[FM_DRUM_TOM], "snare not noisy (%.0f vs tom %.0f)", xr[FM_DRUM_SD], xr[FM_DRUM_TOM]);
	CHECK(xr[FM_DRUM_HH] > 3 * xr[FM_DRUM_TOM], "hi-hat not noisy");
	CHECK(xr[FM_DRUM_BD] < xr[FM_DRUM_TOM], "bass drum above tom");

	/* drums off: nothing */
	fm_synth_init(&g_s, FS_Q8);
	fm_synth_drum(&g_s, FM_DRUM_SD, 127);
	render(buf, FS / 20);
	CHECK(peak_of(buf, FS / 20) == 0, "drum sounded without rhythm mode");

	/* rhythm mode leaves 6 melodic voices */
	fm_synth_init(&g_s, FS_Q8);
	fm_synth_rhythm(&g_s, true);
	fm_synth_program(&g_s, 0, &g_fm_patches[2].p);
	for (unsigned i = 0; i < 8; i++)
		fm_synth_note_on(&g_s, 0, 48 + i, 100);
	render(buf, FM_BLOCK_MAX);
	CHECK(fm_synth_active(&g_s) == 6, "rhythm: %u voices", fm_synth_active(&g_s));
	CHECK(g_s.steals == 2, "rhythm: %u steals", g_s.steals);
	fm_synth_drum(&g_s, FM_DRUM_BD, 127);
	render(buf, FM_BLOCK_MAX);
	CHECK(fm_synth_active(&g_s) == 7, "rhythm: drum channel not counted");
	fm_synth_rhythm(&g_s, false);
	CHECK(g_s.nvoices == 9, "rhythm off: %u voices", g_s.nvoices);
}

/* a hand-built DRO v2: sine A4 on channel 0, 1000 ms, key off, 300 ms */
static void test_dro(void)
{
	static int16_t buf[2 * FS];
	static const uint8_t codemap[] = { 0x20, 0x23, 0x40, 0x43, 0x60, 0x63, 0x80, 0x83, 0xA0, 0xB0, 0xC0 };
	static uint8_t img[256];
	unsigned n = 0, np;
	fm_dro_t d;

	memcpy(img, "DBRAWOPL", 8);
	n = 8;
	img[n++] = 2; img[n++] = 0; img[n++] = 0; img[n++] = 0;	/* v2.0 */
	n += 8;				/* pairs, ms: filled below */
	img[n++] = 0; img[n++] = 0; img[n++] = 0;	/* OPL2, interleaved, uncompressed */
	img[n++] = 0x70; img[n++] = 0x71;	/* short / long delay codes */
	img[n++] = sizeof codemap;
	memcpy(img + n, codemap, sizeof codemap);
	n += sizeof codemap;
	const uint8_t pairs[][2] = {
		{ 0, 0x21 }, { 1, 0x21 }, { 2, 0x3F }, { 3, 0x00 }, { 4, 0xF0 }, { 5, 0xF0 }, { 6, 0x0F }, { 7, 0x0F },
		{ 10, 0x00 }, { 8, 0x44 }, { 9, 0x32 },	/* fnum 0x244 = 580, block 4, key on */
		{ 0x80 | 2, 0x00 },			/* second chip: skipped */
		{ 0x71, 2 }, { 0x70, 231 },		/* (2+1)*256 + 232 = 1000 ms */
		{ 9, 0x12 },				/* key off */
		{ 0x70, 199 }, { 0x70, 99 },		/* 300 ms */
	};
	np = sizeof pairs / sizeof pairs[0];
	memcpy(img + n, pairs, sizeof pairs);
	img[12] = (uint8_t)np;
	img[16] = 1300 & 0xFF; img[17] = 1300 >> 8;

	CHECK(fm_dro_open(&d, img, 10, FS_Q8) == FM_DRO_E_MAGIC, "short header accepted");
	img[0] = 'X';
	CHECK(fm_dro_open(&d, img, 256, FS_Q8) == FM_DRO_E_MAGIC, "bad magic accepted");
	img[0] = 'D';
	img[8] = 1;
	CHECK(fm_dro_open(&d, img, 256, FS_Q8) == FM_DRO_E_VERSION, "v1 accepted");
	img[8] = 2;
	CHECK(fm_dro_open(&d, img, n + 2 * np - 1, FS_Q8) == FM_DRO_E_SHORT, "truncated accepted");
	CHECK(fm_dro_open(&d, img, n + 2 * np, FS_Q8) == FM_DRO_OK, "valid DRO rejected");
	CHECK(d.length_ms == 1300 && d.npairs == np, "header: %u ms, %u pairs", d.length_ms, d.npairs);

	fm_opl_init(&g_o, FS_Q8);
	unsigned total = 0, on_end = 0;
	while (!fm_dro_done(&d) && total < 2 * FS) {
		fm_dro_render(&d, &g_o, buf + total, 100);
		total += 100;
		if (!on_end && !(fm_opl_reg(&g_o, 0xB0) & 0x20))
			on_end = total;
	}
	printf("  DRO: %u samples (want %u), key off after %u, pitch %.3f, %u skipped\n",
			total, 13 * FS / 10, on_end, pitch(buf + FS / 4, FS / 2), d.skipped);
	CHECK(total == 13 * FS / 10, "DRO length %u samples", total);
	CHECK(on_end >= FS && on_end <= FS + 100, "key off at sample %u", on_end);
	CHECK(fabs(pitch(buf + FS / 4, FS / 2) - 580.0 * 49716.0 / 65536.0) < 0.3, "DRO pitch");
	CHECK(d.skipped == 1 && d.elapsed_ms == 1300, "skipped %u, elapsed %u", d.skipped, d.elapsed_ms);
	CHECK(peak_of(buf + FS + FS / 10, FS / 10) == 0, "sound after key off");
}

int main(void)
{
	printf("test_env_times\n");   test_env_times();
	printf("test_env_sustain\n"); test_env_sustain();
	printf("test_note_freq\n");   test_note_freq();
	printf("test_voice\n");       test_voice();
	printf("test_alloc\n");       test_alloc();
	printf("test_patches\n");     test_patches();
	printf("test_opl_regs\n");    test_opl_regs();
	printf("test_rhythm\n");      test_rhythm();
	printf("test_dro\n");         test_dro();
	printf(g_fail ? "FAILED\n" : "ALL PASSED\n");
	return g_fail;
}
