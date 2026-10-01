/* Host unit tests for the envelope and the polyphonic synth (make -C host test). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fm_env.h"
#include "fm_op.h"
#include "fm_synth.h"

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

int main(void)
{
	printf("test_env_times\n");   test_env_times();
	printf("test_env_sustain\n"); test_env_sustain();
	printf("test_note_freq\n");   test_note_freq();
	printf("test_voice\n");       test_voice();
	printf("test_alloc\n");       test_alloc();
	printf("test_patches\n");     test_patches();
	printf(g_fail ? "FAILED\n" : "ALL PASSED\n");
	return g_fail;
}
