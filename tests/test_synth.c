/* Host unit tests for the envelope and the polyphonic synth (make -C tests test). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fm_env.h"
#include "fm_op.h"
#include "fm_synth.h"
#include "fm_dro.h"
#include "fm_midi.h"
#include "fm_smf.h"
#include "fm_evsynth.h"
#include "fm_bank.h"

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
	fm_synth_program(&g_s, 0, &g_fm_patches[0].p);	/* sine */
	fm_synth_cc(&g_s, 0, 7, 127);	/* full volume (the GM default is 100) */
	fm_synth_note_on(&g_s, 0, 69, 127);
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

	/* velocity 64: 40 log10(64 / 127) = -11.9 dB -> 16 TL steps = 12 dB */
	fm_synth_note_on(&g_s, 0, 69, 64);
	render(buf, FS / 2);
	int p2 = 0;
	for (unsigned i = FS / 4; i < FS / 2; i++)
		if (abs(buf[i]) > p2) p2 = abs(buf[i]);
	double db = 20.0 * log10((double)p2 / peak);
	printf("  velocity 64: %.2f dB\n", db);
	CHECK(fabs(db + 12.0) < 0.6, "velocity %.2f dB", db);
	fm_synth_silence(&g_s);
}

/* The voice playing chan / note (the latest, if several), else FM_VOICES.
 * Tests find voices so: which channel a note gets is the allocator's choice
 * (on OPL3 it keeps pairable channels free), not first-come order. */
static unsigned voice_of(unsigned chan, unsigned note)
{
	unsigned best = FM_VOICES;
	for (unsigned i = 0; i < FM_VOICES; i++)
		if (g_s.v[i].patch && g_s.v[i].chan == chan && g_s.v[i].note == note &&
				(best == FM_VOICES || (int32_t)(g_s.v[i].age - g_s.v[best].age) > 0))
			best = i;
	return best;
}

/* the voice the last note-on took */
static unsigned last_voice(void)
{
	unsigned best = 0;
	for (unsigned i = 1; i < FM_VOICES; i++)
		if ((int32_t)(g_s.v[i].age - g_s.v[best].age) > 0)
			best = i;
	return best;
}

/* operator register of a voice's channel, in its register bank */
static uint16_t vreg(unsigned base, unsigned c, unsigned k)
{
	return (uint16_t)(fm_opl_chan_bank(c) + base + fm_opl_slot_off(c, k));
}

/* the pan bits fm_synth writes for a centred channel */
#if FM_OPL3
#define PAN_BOTH 0x30u
#else
#define PAN_BOTH 0x00u
#endif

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

	/* mono mode (CC126): each note takes over the channel's voice, cutting the
	 * last one's release; other channels and poly mode (CC127) as before */
	fm_synth_init(&g_s, FS_Q8);
	fm_synth_program(&g_s, 0, &g_fm_patches[0].p);
	fm_synth_program(&g_s, 1, &g_fm_patches[0].p);
	fm_synth_cc(&g_s, 0, 126, 1);
	CHECK(g_s.ch[0].mono && !g_s.ch[1].mono, "mono on");
	fm_synth_note_on(&g_s, 1, 40, 100);
	fm_synth_note_on(&g_s, 0, 60, 100);
	fm_synth_note_off(&g_s, 0, 60);
	render(buf, FM_BLOCK_MAX);
	fm_synth_note_on(&g_s, 0, 62, 100);	/* 60 still releasing: its voice */
	fm_synth_note_on(&g_s, 0, 64, 100);	/* 62 held: its voice too */
	unsigned m64 = voice_of(0, 64);
	CHECK(fm_synth_active(&g_s) == 2 && m64 < FM_VOICES && voice_of(0, 60) == FM_VOICES &&
			voice_of(0, 62) == FM_VOICES && voice_of(1, 40) < FM_VOICES, "mono: %u active",
			fm_synth_active(&g_s));
	fm_synth_cc(&g_s, 0, 127, 0);
	CHECK(!g_s.ch[0].mono && !g_s.v[m64].keyed, "poly on: notes off");
	fm_synth_note_on(&g_s, 0, 65, 100);
	fm_synth_note_on(&g_s, 0, 67, 100);
	CHECK(fm_synth_active(&g_s) == 4, "poly: %u active", fm_synth_active(&g_s));
	CHECK(g_s.steals == 0, "mono stole %u", g_s.steals);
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

	/* rhythm mode leaves 3 voices fewer (6, or 15 on OPL3) */
	fm_synth_init(&g_s, FS_Q8);
	fm_synth_rhythm(&g_s, true);
	fm_synth_program(&g_s, 0, &g_fm_patches[2].p);
	for (unsigned i = 0; i < FM_VOICES - 1u; i++)
		fm_synth_note_on(&g_s, 0, 48 + i, 100);
	render(buf, FM_BLOCK_MAX);
	CHECK(fm_synth_active(&g_s) == FM_VOICES - 3u, "rhythm: %u voices", fm_synth_active(&g_s));
	CHECK(g_s.steals == 2, "rhythm: %u steals", g_s.steals);
	for (unsigned i = 6; i < 9; i++)
		CHECK(!g_s.v[i].keyed, "rhythm: note on drum channel %u", i);
	fm_synth_drum(&g_s, FM_DRUM_BD, 127);
	render(buf, FM_BLOCK_MAX);
	CHECK(fm_synth_active(&g_s) == FM_VOICES - 2u, "rhythm: drum channel not counted");
	fm_synth_rhythm(&g_s, false);
	CHECK(g_s.nvoices == FM_VOICES, "rhythm off: %u voices", g_s.nvoices);
}

/* ---- MIDI layer ---- */

static int peak_range(const int16_t *x, unsigned n)
{
	int p = 0;
	for (unsigned i = 0; i < n; i++)
		if (abs(x[i]) > p) p = abs(x[i]);
	return p;
}

/* sine on channel 0 at full volume */
static void midi_setup(void)
{
	fm_synth_init(&g_s, FS_Q8);
	fm_synth_program(&g_s, 0, &g_fm_patches[0].p);
	fm_synth_cc(&g_s, 0, 7, 127);
}

/* pitch of a held note after a change: settle, then measure 1/4 s */
static double pitch_now(void)
{
	static int16_t buf[FS / 4];
	render(buf, FS / 50);
	render(buf, FS / 4);
	return pitch(buf, FS / 4);
}

static void test_pitch_q8(void)
{
	double worst = 0;
	for (int p = 0; p <= 127 * 256; p += 37) {
		double want = 440.0 * pow(2.0, (p / 256.0 - 69.0) / 12.0);
		double got = fm_pitch_freq_q8(p) / 256.0;
		double cents = fabs(1200.0 * log2(got / want));
		if (cents > worst) worst = cents;
	}
	printf("  fm_pitch_freq_q8: worst %.2f cents\n", worst);
	CHECK(worst < 1.5, "pitch error %.2f cents", worst);
	CHECK(fm_pitch_freq_q8(-5000) == fm_note_freq_q8(0), "clamp low");
	CHECK(fm_pitch_freq_q8(200 << 8) == fm_note_freq_q8(127), "clamp high");
}

static void test_bend(void)
{
	midi_setup();
	fm_synth_midi(&g_s, 0x90, 69, 127);
	double f0 = pitch_now();
	fm_synth_midi(&g_s, 0xE0, 0x7F, 0x7F);	/* full up, default range 2 */
	double fu = pitch_now();
	fm_synth_midi(&g_s, 0xE0, 0x00, 0x00);	/* full down */
	double fd = pitch_now();
	/* RPN 0 = 12 semitones, then half up = +6 */
	fm_synth_midi(&g_s, 0xB0, 101, 0);
	fm_synth_midi(&g_s, 0xB0, 100, 0);
	fm_synth_midi(&g_s, 0xB0, 6, 12);
	fm_synth_midi(&g_s, 0xB0, 38, 0);
	fm_synth_midi(&g_s, 0xE0, 0x00, 0x60);	/* 0x3000 = 8192 + 4096 */
	double f6 = pitch_now();
	/* a new note picks up the bend */
	fm_synth_midi(&g_s, 0x80, 69, 0);
	fm_synth_midi(&g_s, 0x90, 57, 127);
	double f6b = pitch_now();
	/* NRPN data entry is ignored */
	fm_synth_midi(&g_s, 0xB0, 99, 0);
	fm_synth_midi(&g_s, 0xB0, 98, 0);
	fm_synth_midi(&g_s, 0xB0, 6, 2);
	double f6c = pitch_now();
	/* reset all controllers: bend centred */
	fm_synth_midi(&g_s, 0xB0, 121, 0);
	double fr = pitch_now();
	printf("  bend: %.2f  up %.2f  down %.2f  +6 %.2f / %.2f  reset %.2f\n", f0, fu, fd, f6, f6b, fr);
	CHECK(rel_err(fu, 440.0 * pow(2.0, 8191.0 / 8192.0 * 2.0 / 12.0)) < 0.003, "bend up %.2f", fu);
	CHECK(rel_err(fd, 391.995) < 0.003, "bend down %.2f", fd);
	CHECK(rel_err(f6, 622.254) < 0.003, "bend +6 %.2f", f6);
	CHECK(rel_err(f6b, 311.127) < 0.003, "new note +6 %.2f", f6b);
	CHECK(rel_err(f6c, f6b) < 0.001, "NRPN changed the range: %.2f", f6c);
	CHECK(rel_err(fr, 220.0) < 0.003, "reset %.2f", fr);
	fm_synth_silence(&g_s);
}

static void test_volume(void)
{
	static int16_t buf[FS / 4];
	midi_setup();
	fm_synth_midi(&g_s, 0x90, 69, 127);
	render(buf, FS / 4);
	int p0 = peak_range(buf, FS / 4);
	fm_synth_midi(&g_s, 0xB0, 7, 64);	/* on a held note */
	render(buf, FS / 50);
	render(buf, FS / 4);
	int p1 = peak_range(buf, FS / 4);
	fm_synth_midi(&g_s, 0xB0, 11, 64);
	render(buf, FS / 50);
	render(buf, FS / 4);
	int p2 = peak_range(buf, FS / 4);
	double d1 = 20 * log10((double)p1 / p0), d2 = 20 * log10((double)p2 / p0);
	printf("  CC7 64: %.2f dB, + CC11 64: %.2f dB\n", d1, d2);
	CHECK(fabs(d1 + 12.0) < 0.6, "CC7 %.2f dB", d1);
	CHECK(fabs(d2 + 24.0) < 0.8, "CC7+CC11 %.2f dB", d2);
	fm_synth_midi(&g_s, 0xB0, 7, 0);
	render(buf, FS / 4);
	CHECK(peak_range(buf, FS / 4) < 64, "CC7 0 not silent: %d", peak_range(buf, FS / 4));
	fm_synth_silence(&g_s);
}

static void test_sustain(void)
{
	static int16_t buf[FS / 10];
	midi_setup();
	fm_synth_midi(&g_s, 0xB0, 64, 127);
	fm_synth_midi(&g_s, 0x90, 60, 100);
	fm_synth_midi(&g_s, 0x90, 64, 100);
	fm_synth_midi(&g_s, 0x80, 60, 0);
	fm_synth_midi(&g_s, 0x90, 64, 0);	/* note on, velocity 0 = off */
	render(buf, FS / 10);
	CHECK(fm_synth_active(&g_s) == 2, "pedal: %u sounding", fm_synth_active(&g_s));
	unsigned s60 = voice_of(0, 60);
	CHECK(s60 < FM_VOICES && g_s.v[s60].keyed && g_s.v[s60].sustained, "pedal: note 60 keyed %d sustained %d",
			g_s.v[s60].keyed, g_s.v[s60].sustained);
	/* a third note while the pedal is down, still held by its key */
	fm_synth_midi(&g_s, 0x90, 67, 100);
	fm_synth_midi(&g_s, 0xB0, 64, 0);
	render(buf, FS / 10);
	CHECK(fm_synth_active(&g_s) == 1, "pedal up: %u sounding", fm_synth_active(&g_s));
	/* all notes off is held by the pedal too */
	fm_synth_midi(&g_s, 0xB0, 64, 127);
	fm_synth_midi(&g_s, 0xB0, 123, 0);
	render(buf, FS / 10);
	CHECK(fm_synth_active(&g_s) == 1, "all notes off under pedal: %u", fm_synth_active(&g_s));
	fm_synth_midi(&g_s, 0xB0, 64, 0);
	render(buf, FS / 10);
	CHECK(fm_synth_active(&g_s) == 0, "all notes off then pedal up: %u", fm_synth_active(&g_s));
	/* stealing prefers pedal-held voices to key-held ones */
	midi_setup();
	fm_synth_midi(&g_s, 0x90, 40, 100);	/* oldest, held by key */
	fm_synth_midi(&g_s, 0xB0, 64, 127);
	for (unsigned i = 1; i < FM_VOICES; i++)
		fm_synth_midi(&g_s, 0x90, (uint8_t)(40 + i), 100);
	fm_synth_midi(&g_s, 0x80, 45, 0);	/* pedal holds it */
	unsigned v45 = voice_of(0, 45);
	fm_synth_midi(&g_s, 0x90, 120, 100);	/* above every held note, so not a retrigger */
	CHECK(v45 < FM_VOICES && g_s.v[v45].note == 120, "stole a voice other than the pedal-held one");
	/* all sound off: silent at once */
	fm_synth_midi(&g_s, 0xB0, 120, 0);
	render(buf, FS / 100);
	CHECK(fm_synth_active(&g_s) == 0, "all sound off: %u", fm_synth_active(&g_s));
}

static void test_vibrato(void)
{
	static int16_t buf[FS / 2];
	double lo = 1e9, hi = 0;
	midi_setup();
	fm_synth_midi(&g_s, 0x90, 69, 127);
	fm_synth_midi(&g_s, 0xB0, 1, 127);
	render(buf, FS / 2);
	/* pitch in 20 ms windows over 1/2 s: covers ~3 LFO cycles */
	for (unsigned w = 0; w + FS / 50 <= FS / 2; w += FS / 50) {
		double f = pitch(buf + w, FS / 50);
		if (f < lo) lo = f;
		if (f > hi) hi = f;
	}
	double cents = 1200.0 * log2(hi / lo);
	printf("  vibrato CC1 127: %.1f .. %.1f Hz (%.0f cents peak to peak)\n", lo, hi, cents);
	CHECK(cents > 60 && cents < 110, "vibrato %.0f cents", cents);
	fm_synth_midi(&g_s, 0xB0, 1, 0);
	double f = pitch_now();
	CHECK(rel_err(f, 440.0) < 0.002, "vibrato off: %.2f", f);
	fm_synth_silence(&g_s);
}

/* test bank: every program a sine an octave up; percussion a fixed note */
static fm_instr_t g_mel[128], g_perc[FM_PERC_COUNT];
static const fm_bank_t g_bank = { .mel = g_mel, .perc = g_perc };

static void test_program(void)
{
	midi_setup();
	fm_synth_program(&g_s, 0, NULL);
	fm_synth_midi(&g_s, 0xC0, 33, 0);	/* electric bass: family 4 -> built-in "bass" */
	fm_synth_midi(&g_s, 0x90, 40, 100);
	CHECK(g_s.v[last_voice()].patch == &g_fm_patches[6].p, "program 33 -> %p",
			(const void *)g_s.v[last_voice()].patch);
	fm_synth_midi(&g_s, 0xC0, 0, 0);
	fm_synth_midi(&g_s, 0x90, 41, 100);
	CHECK(g_s.v[last_voice()].patch == &g_fm_patches[1].p, "program 0 -> %p",
			(const void *)g_s.v[last_voice()].patch);

	for (unsigned i = 0; i < 128; i++) {
		g_mel[i].p = g_fm_patches[0].p;
		g_mel[i].transpose = 12;
	}
	for (unsigned i = 0; i < FM_PERC_COUNT; i++) {
		g_perc[i].p = g_fm_patches[0].p;
		g_perc[i].fixed = (uint8_t)(60 + i);
	}
	midi_setup();
	fm_synth_bank(&g_s, &g_bank);
	fm_synth_midi(&g_s, 0xC0, 5, 0);	/* program change drops the fm_synth_program() override */
	fm_synth_midi(&g_s, 0x90, 57, 127);
	double f = pitch_now();
	printf("  bank transpose: note 57 -> %.2f Hz\n", f);
	CHECK(rel_err(f, 440.0) < 0.002, "transpose %.2f", f);
	CHECK(g_s.v[last_voice()].patch == &g_mel[5].p, "bank program 5");
	fm_synth_silence(&g_s);

	/* melodic drums: fixed notes on the 9 voices, rhythm mode stays off */
	fm_synth_drum_mode(&g_s, FM_DRUMS_MELODIC);
	fm_synth_midi(&g_s, 0x99, 36, 100);
	CHECK(g_s.v[last_voice()].chan == FM_DRUM_CHAN && g_s.v[last_voice()].key == 61, "perc 36: chan %u key %u",
			g_s.v[last_voice()].chan, g_s.v[last_voice()].key);
	CHECK(!(fm_opl_reg(&g_s.opl, 0xBD) & FM_RHY_ON) && g_s.nvoices == FM_VOICES, "melodic drums: rhythm on");
	fm_synth_midi(&g_s, 0x99, 20, 100);	/* not a GM drum note */
	CHECK(fm_synth_active(&g_s) == 1, "perc 20 sounded");
	/* channel 10 as a melodic channel */
	fm_synth_drum_mode(&g_s, FM_DRUMS_NONE);
	fm_synth_midi(&g_s, 0x99, 20, 100);
	CHECK(fm_synth_active(&g_s) == 2 && g_s.v[last_voice()].key == 32, "drums off: chan 10 note 20 -> key %u",
			g_s.v[last_voice()].key);
	fm_synth_silence(&g_s);
}

static void test_gm_drums(void)
{
	static int16_t buf[FS / 20];
	midi_setup();
	for (unsigned i = 0; i < 8; i++)
		fm_synth_midi(&g_s, 0x90, (uint8_t)(48 + i), 100);
	CHECK(fm_synth_active(&g_s) == 8, "8 notes before drums");
	fm_synth_midi(&g_s, 0x99, 72, 100);	/* long whistle: no OPL drum, nothing happens */
	CHECK(g_s.nvoices == FM_VOICES, "whistle switched rhythm mode on");
	fm_synth_midi(&g_s, 0x99, 38, 120);	/* snare: rhythm mode on */
	CHECK(g_s.nvoices == FM_VOICES - 3u && (fm_opl_reg(&g_s.opl, 0xBD) & (FM_RHY_ON | FM_RHY_SD)) == (FM_RHY_ON | FM_RHY_SD),
			"snare: nvoices %u BD %02x", g_s.nvoices, fm_opl_reg(&g_s.opl, 0xBD));
	render(buf, FS / 20);
	CHECK(peak_range(buf, FS / 20) > 1000, "snare silent");
	/* toms are pitched: high tom 50 -> note 62 on channel 8 */
	fm_synth_midi(&g_s, 0x99, 50, 100);
	unsigned block, fnum;
	fm_opl_freq_to_fnum(fm_note_freq_q8(62), &block, &fnum);
	CHECK(fm_opl_reg(&g_s.opl, 0xA8) == (fnum & 0xFF) && (fm_opl_reg(&g_s.opl, 0xB8) & 0x1F) == ((block << 2) | (fnum >> 8)),
			"tom pitch %02x %02x", fm_opl_reg(&g_s.opl, 0xA8), fm_opl_reg(&g_s.opl, 0xB8));
	CHECK(fm_opl_reg(&g_s.opl, 0xBD) & FM_RHY_TOM, "tom not keyed");
	/* quieter channel: higher TL on the snare carrier (CC7 127 -> 64: +16 steps) */
	fm_synth_midi(&g_s, 0xB9, 7, 127);
	fm_synth_midi(&g_s, 0x99, 38, 127);
	unsigned tl_loud = fm_opl_reg(&g_s.opl, 0x40 + fm_opl_slot_off(7, 1)) & 0x3F;
	fm_synth_midi(&g_s, 0xB9, 7, 64);
	fm_synth_midi(&g_s, 0x99, 38, 127);
	unsigned tl_soft = fm_opl_reg(&g_s.opl, 0x40 + fm_opl_slot_off(7, 1)) & 0x3F;
	CHECK(tl_soft == tl_loud + 16, "drum CC7: TL %u -> %u", tl_loud, tl_soft);
	/* GM reset: rhythm mode off, controllers back */
	fm_synth_reset(&g_s);
	CHECK(g_s.nvoices == FM_VOICES && !(fm_opl_reg(&g_s.opl, 0xBD) & FM_RHY_ON), "reset kept rhythm mode");
	CHECK(g_s.ch[9].vol == 100 && g_s.ch[0].bend == 8192, "reset controllers");
}

static void test_midi_parser(void)
{
	static const uint8_t in[] = {
		0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7,	/* GM System On */
		0xC0, 0x18,				/* program 24 (one data byte) */
		0x90, 60, 100, 64, 100,			/* running status: two notes */
		0xF8,					/* clock in between */
		67, 0xFE, 100,				/* active sensing inside a message */
		0xF0, 0x41, 0x10, 0x42, 0x12, 0x90, 0x40, 0xF7,	/* other SysEx: data ignored */
		72, 100,				/* running status was cancelled: dropped */
		0xB0, 7, 90,
		0xF2, 0x10, 0x20,			/* song position: skipped */
		0xE0, 0x00,				/* incomplete bend ... */
		0x80, 60, 0,				/* ... a new status replaces it */
	};
	fm_midi_in_t p;

	fm_synth_init(&g_s, FS_Q8);
	g_s.ch[0].vol = 5;			/* the GM reset puts it back to 100 */
	fm_midi_in_init(&p);
	for (unsigned i = 0; i < sizeof in; i++)
		fm_midi_in_byte(&p, &g_s, in[i]);
	unsigned keyed = 0;
	for (unsigned i = 0; i < FM_VOICES; i++)
		keyed += g_s.v[i].keyed;
	CHECK(g_s.ch[0].program == 24, "program %u", g_s.ch[0].program);
	CHECK(keyed == 2, "%u notes held (want 64, 67)", keyed);
	CHECK(voice_of(0, 60) < FM_VOICES && !g_s.v[voice_of(0, 60)].keyed, "note 60 not released");
	CHECK(g_s.ch[0].vol == 90, "CC7 %u", g_s.ch[0].vol);
	CHECK(g_s.ch[0].bend == 8192, "half a bend message applied");

	/* USB-MIDI packets: the bytes the code index says, SysEx across packets */
	static const uint8_t pk[][4] = {
		{ 0x04, 0xF0, 0x7E, 0x7F },	/* SysEx starts / continues */
		{ 0x07, 0x09, 0x01, 0xF7 },	/* ... ends with three: GM System On */
		{ 0x0C, 0xC1, 0x20, 0x55 },	/* program change: one data byte (0x55 not sent) */
		{ 0x09, 0x91, 50, 90 },		/* note on */
		{ 0x00, 0x91, 51, 90 },		/* reserved code index: nothing */
		{ 0x0F, 0xF8, 0x00, 0x00 },	/* single byte: clock */
	};
	static const bool chan_msg[] = { false, false, true, true, false, false };
	g_s.ch[1].vol = 5;
	fm_midi_in_init(&p);
	for (unsigned i = 0; i < sizeof pk / sizeof pk[0]; i++)
		CHECK(fm_midi_in_usb(&p, &g_s, pk[i]) == chan_msg[i], "packet %u: channel message?", i);
	CHECK(g_s.ch[1].vol == 100, "SysEx across packets: GM reset");
	CHECK(g_s.ch[1].program == 0x20, "program %u", g_s.ch[1].program);
	CHECK(voice_of(1, 50) < FM_VOICES && g_s.v[voice_of(1, 50)].keyed && voice_of(1, 51) >= FM_VOICES,
			"note from a packet; none from the reserved one");
	fm_synth_silence(&g_s);
}

/* ---- Standard MIDI File player ---- */

/* tiny SMF builder */
static uint8_t g_smf[200000];
static uint32_t g_smf_len, g_trk_start;

static void sb(uint8_t b) { g_smf[g_smf_len++] = b; }
static void sb32(uint32_t v) { sb((uint8_t)(v >> 24)); sb((uint8_t)(v >> 16)); sb((uint8_t)(v >> 8)); sb((uint8_t)v); }
static void svlq(uint32_t v)
{
	uint8_t tmp[5];
	int n = 0;
	do { tmp[n++] = (uint8_t)(v & 0x7F); v >>= 7; } while (v);
	while (n--) sb((uint8_t)(tmp[n] | (n ? 0x80 : 0)));
}
static void smf_head(unsigned fmt, unsigned ntrk, unsigned div)
{
	g_smf_len = 0;
	sb('M'); sb('T'); sb('h'); sb('d'); sb32(6);
	sb(0); sb((uint8_t)fmt); sb(0); sb((uint8_t)ntrk); sb((uint8_t)(div >> 8)); sb((uint8_t)div);
}
static void trk_begin(void) { sb('M'); sb('T'); sb('r'); sb('k'); sb32(0); g_trk_start = g_smf_len; }
static void trk_end(void)
{
	uint32_t n;
	svlq(0); sb(0xFF); sb(0x2F); sb(0);
	n = g_smf_len - g_trk_start;
	g_smf[g_trk_start - 4] = (uint8_t)(n >> 24); g_smf[g_trk_start - 3] = (uint8_t)(n >> 16);
	g_smf[g_trk_start - 2] = (uint8_t)(n >> 8); g_smf[g_trk_start - 1] = (uint8_t)n;
}
static void ev_tempo(uint32_t dt, uint32_t us) { svlq(dt); sb(0xFF); sb(0x51); sb(3); sb((uint8_t)(us >> 16)); sb((uint8_t)(us >> 8)); sb((uint8_t)us); }
static void ev2(uint32_t dt, int st, uint8_t a, uint8_t b) { svlq(dt); if (st >= 0) sb((uint8_t)st); sb(a); sb(b); }

static fm_smf_t g_m;

/* render whole frames up to absolute frame 'to' */
static uint32_t g_at;
static void smf_to(uint32_t to)
{
	static int16_t buf[4096];
	while (g_at < to) {
		unsigned k = to - g_at > 4096 ? 4096 : to - g_at;
		fm_smf_render(&g_m, &g_s, buf, k);
		g_at += k;
	}
}

static void test_smf_timing(void)
{
	/* format 1, 96 ticks/quarter. Track 0: 120 bpm, at tick 96 -> 240 bpm.
	 * Track 1: A4 on at 0, off at 96 (0.5 s, running status note-on vel 0),
	 * C5 at 144 (0.625 s), off at 192 (0.75 s). */
	smf_head(1, 2, 96);
	trk_begin(); ev_tempo(0, 500000); ev_tempo(96, 250000); trk_end();
	trk_begin(); ev2(0, 0x90, 69, 100); ev2(96, -1, 69, 0); ev2(48, -1, 72, 100); ev2(48, 0x80, 72, 0); trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "open");
	CHECK(g_m.length_ms == 750, "length %u ms", g_m.length_ms);
	midi_setup();
	g_at = 0;
	smf_to(FS / 2);
	unsigned a4 = voice_of(0, 69);
	CHECK(a4 < FM_VOICES && g_s.v[a4].keyed, "A4 not held at 0.5 s - 1 frame");
	smf_to(FS / 2 + 1);
	CHECK(!g_s.v[a4].keyed, "A4 still held at 0.5 s");
	smf_to(FS * 5 / 8);
	CHECK(voice_of(0, 72) == FM_VOICES || !g_s.v[voice_of(0, 72)].keyed, "C5 early");
	smf_to(FS * 5 / 8 + 1);
	unsigned held = 0;
	for (unsigned i = 0; i < FM_VOICES; i++)
		held += g_s.v[i].keyed && g_s.v[i].note == 72;
	CHECK(held == 1, "C5 not on at 0.625 s");
	smf_to(FS * 3 / 4 + 1);
	CHECK(fm_smf_done(&g_m) && g_m.notes == 2, "done %d notes %u", fm_smf_done(&g_m), g_m.notes);
	CHECK(fm_smf_pos_ms(&g_m) == 750, "pos %u ms", fm_smf_pos_ms(&g_m));
	fm_synth_silence(&g_s);

	/* no drift: 7000 one-tick steps at 333333 us / 7 ticks = 333.333 s */
	smf_head(0, 1, 7);
	trk_begin();
	ev_tempo(0, 333333);
	sb(0x00); sb(0xB0); sb(7); sb(100);
	for (unsigned i = 0; i < 7000; i++)
		ev2(1, -1, 7, 100);
	trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "open long");
	CHECK(g_m.length_ms == 333333, "long: length %u ms", g_m.length_ms);
	midi_setup();
	g_at = 0;
	while (!fm_smf_done(&g_m))
		smf_to(g_at + 4096);
	/* exact end: 333333000 us * 32000 / 1e6 = 10666656 frames */
	CHECK(g_m.play.frames == 10666656u, "long: ended at frame %u", g_m.play.frames);
}

/* seek on a song: skip forward, a small budget, rewind (loops again) */
static void test_smf_seek(void)
{
	fm_evplay_t ep;
	fm_ev_sink_t sink = fm_evsynth_sink(&g_s);
	unsigned calls = 0;

	/* as test_smf_timing: A4 0..0.5 s, C5 0.625..0.75 s */
	smf_head(1, 2, 96);
	trk_begin(); ev_tempo(0, 500000); ev_tempo(96, 250000); trk_end();
	trk_begin(); ev2(0, 0x90, 69, 100); ev2(96, -1, 69, 0); ev2(48, -1, 72, 100); ev2(48, 0x80, 72, 0); trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "seek: open");
	midi_setup();
	fm_evplay_init(&ep);
	CHECK(fm_evplay_skip(&ep, &g_s.opl, &sink, fm_smf_pop, &g_m, FS / 4, 100), "seek: skip to 0.25 s");
	unsigned a4 = voice_of(0, 69);
	CHECK(ep.frames == FS / 4 && a4 < FM_VOICES && g_s.v[a4].keyed, "seek: at %u, A4 held", ep.frames);
	while (!fm_evplay_skip(&ep, &g_s.opl, &sink, fm_smf_pop, &g_m, FS * 11 / 16, 1))
		calls++;
	CHECK(calls >= 2, "seek: a budget of 1 took %u extra calls", calls);
	CHECK(ep.frames == FS * 11 / 16 && !g_s.v[a4].keyed, "seek: at %u, A4 released", ep.frames);
	unsigned c5 = voice_of(0, 72);
	CHECK(c5 < FM_VOICES && g_s.v[c5].keyed && ep.notes == 2, "seek: C5 held, %u notes", ep.notes);
	CHECK(fm_evplay_skip(&ep, &g_s.opl, &sink, fm_smf_pop, &g_m, 10 * FS, 100), "seek: past the end");
	CHECK(ep.ended && ep.frames == FS * 3 / 4, "seek: ended %d at %u", ep.ended, ep.frames);
	fm_synth_silence(&g_s);

	/* loop once (5 s in all, test_smf_misc): rewind puts the loop back */
	smf_head(0, 1, 100);
	trk_begin(); ev_tempo(0, 1000000); ev2(0, 0x90, 60, 100); ev2(100, 0xB0, 111, 0);
	ev2(0, 0x90, 64, 100); ev2(200, 0x80, 64, 0); trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "seek: open loop");
	fm_smf_loop(&g_m, 1);
	midi_setup();
	fm_evplay_init(&ep);
	CHECK(fm_evplay_skip(&ep, &g_s.opl, &sink, fm_smf_pop, &g_m, 100 * FS, 1000) && ep.frames == 5 * FS,
			"seek: looped song ended at %u", ep.frames);
	fm_smf_rewind(&g_m);
	midi_setup();
	fm_evplay_init(&ep);
	CHECK(fm_evplay_skip(&ep, &g_s.opl, &sink, fm_smf_pop, &g_m, 4 * FS, 1000) && !ep.ended
			&& ep.frames == 4 * FS, "seek: after rewind, at %u ended %d", ep.frames, ep.ended);
	CHECK(fm_evplay_skip(&ep, &g_s.opl, &sink, fm_smf_pop, &g_m, 100 * FS, 1000) && ep.frames == 5 * FS,
			"seek: rewound song ended at %u (loop not restored?)", ep.frames);
	fm_synth_silence(&g_s);
}

static void test_smf_misc(void)
{
	/* format 2: tracks one after another, each from its own time 0 */
	smf_head(2, 2, 100);
	trk_begin(); ev_tempo(0, 1000000); ev2(0, 0x90, 60, 100); ev2(100, 0x80, 60, 0); trk_end();
	trk_begin(); ev2(50, 0x90, 62, 100); ev2(100, 0x80, 62, 0); trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "open fmt 2");
	CHECK(g_m.length_ms == 2500, "fmt 2 length %u", g_m.length_ms);

	/* loop: CC111 at tick 100 (1 s), song 3 s, loop once more -> 5 s */
	smf_head(0, 1, 100);
	trk_begin(); ev_tempo(0, 1000000); ev2(0, 0x90, 60, 100); ev2(100, 0xB0, 111, 0);
	ev2(0, 0x90, 64, 100); ev2(200, 0x80, 64, 0); trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "open loop");
	CHECK(g_m.length_ms == 3000 && !g_m.have_loop, "loop: length %u, loop point kept from the scan", g_m.length_ms);
	fm_smf_loop(&g_m, 1);
	midi_setup();
	g_at = 0;
	while (!fm_smf_done(&g_m) && g_at < 20 * FS)
		smf_to(g_at + 1000);
	CHECK(fm_smf_pos_ms(&g_m) == 5000 && g_m.notes == 3, "loop: ended at %u ms, %u notes", fm_smf_pos_ms(&g_m),
			g_m.notes);
	/* forever, on a loop holding no time: must stop, not hang */
	smf_head(0, 1, 100);
	trk_begin(); ev2(0, 0x90, 60, 100); ev2(0, 0xB0, 111, 0); trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "open empty loop");
	fm_smf_loop(&g_m, -1);
	g_at = 0;
	smf_to(1000);
	CHECK(fm_smf_done(&g_m), "empty loop did not end");

	/* GM System On in the file resets the synth; unknown meta / SysEx skipped */
	smf_head(0, 1, 96);
	trk_begin();
	svlq(0); sb(0xFF); sb(0x01); sb(3); sb('a'); sb('b'); sb('c');
	svlq(0); sb(0xF0); sb(5); sb(0x7E); sb(0x7F); sb(0x09); sb(0x01); sb(0xF7);
	svlq(0); sb(0xF0); sb(3); sb(0x43); sb(0x10); sb(0xF7);
	ev2(0, 0xB0, 7, 33);
	trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "open sysex");
	midi_setup();
	g_s.ch[3].vol = 1;
	g_at = 0;
	smf_to(100);
	CHECK(g_s.ch[3].vol == 100 && g_s.ch[0].vol == 33 && g_m.skipped == 1, "sysex: vol %u %u skipped %u",
			g_s.ch[3].vol, g_s.ch[0].vol, g_m.skipped);

	/* SMPTE: 25 fps x 40 ticks = 1000 ticks/s, tempo ignored */
	smf_head(0, 1, 0xE728);
	trk_begin(); ev_tempo(0, 123456); ev2(500, 0x90, 60, 100); trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK && g_m.smpte, "open SMPTE");
	CHECK(g_m.length_ms == 500, "SMPTE length %u", g_m.length_ms);

	/* bad and truncated files */
	CHECK(fm_smf_open(&g_m, (const uint8_t *)"RIFF0000", 8, FS_Q8) == FM_SMF_E_MAGIC, "magic");
	smf_head(3, 1, 96);
	trk_begin(); trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_E_FORMAT, "format 3");
	smf_head(0, 1, 96);
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_E_SHORT, "no tracks");
	smf_head(0, 1, 96);
	trk_begin(); ev2(0, 0x90, 60, 100); ev2(96, 0x80, 60, 0); trk_end();
	for (uint32_t cut = 14; cut < g_smf_len; cut++) {	/* every truncation: no crash, ends */
		int rc = fm_smf_open(&g_m, g_smf, cut, FS_Q8);
		if (rc)
			continue;
		g_at = 0;
		smf_to(FS);
		CHECK(fm_smf_done(&g_m), "cut at %u never ends", cut);
	}
	fm_synth_silence(&g_s);
}

/* ---- streaming: a source behind a read callback ---- */

typedef struct {
	fm_src_t src;
	const uint8_t *img;
	uint32_t reads, max_n, fail_at;	/* fail_at: reads touching it fail (0 = never) */
} test_src_t;

static int test_read(fm_src_t *s, uint32_t off, void *buf, uint32_t n)
{
	test_src_t *t = (test_src_t *)s;

	t->reads++;
	if (n > t->max_n)
		t->max_n = n;
	if (t->fail_at && off + n > t->fail_at)
		return -1;
	memcpy(buf, t->img + off, n);
	return 0;
}

static void test_src_init(test_src_t *t, const uint8_t *img, uint32_t len, uint32_t fail_at)
{
	memset(t, 0, sizeof(*t));
	t->src.len = len;
	t->src.read = test_read;
	t->img = img;
	t->fail_at = fail_at;
}

/* the events from memory and through windows must be the same */
static unsigned same_events(int loops, test_src_t *ts)
{
	static fm_smf_t a, b;
	unsigned n = 0;

	if (fm_smf_open(&a, g_smf, g_smf_len, FS_Q8) || fm_smf_open_src(&b, &ts->src, FS_Q8))
		return 0;
	if (a.length_ms != b.length_ms)
		return 0;
	fm_smf_loop(&a, loops);
	fm_smf_loop(&b, loops);
	for (;;) {
		fm_ev_t x, y;
		fm_smf_next(&a, &x);
		fm_smf_next(&b, &y);
		if (x.wait != y.wait || x.type != y.type || x.a != y.a || x.b != y.b || x.c != y.c)
			return 0;
		n++;
		if (x.type == FM_EV_END)
			return n;
	}
}

/* fm_ev_pop_t that has nothing ready every other call (a slow feeder) */
static unsigned g_pop_calls;
static bool slow_pop(void *ctx, fm_ev_t *ev)
{
	if (g_pop_calls++ & 1u)
		return false;
	fm_smf_next(ctx, ev);
	return true;
}

static void test_smf_stream(void)
{
	test_src_t ts;
	unsigned n;

	/* format 1, 12 tracks interleaved in time, each longer than a window,
	 * with a loop marker and tempo changes */
	smf_head(1, 12, 96);
	for (unsigned k = 0; k < 12; k++) {
		trk_begin();
		if (!k) {
			ev_tempo(0, 500000);
			ev2(0, 0xB0, 111, 0);
		}
		for (unsigned i = 0; i < 100; i++) {
			if (!k && i == 50)
				ev_tempo(0, 400000);
			ev2(i ? 7 + k % 3 : k, 0x90 | k, (uint8_t)(40 + (i + k) % 40), 100);
			ev2(5, -1, (uint8_t)(40 + (i + k) % 40), 0);
		}
		trk_end();
	}
	test_src_init(&ts, g_smf, g_smf_len, 0);
	n = same_events(0, &ts);
	CHECK(n > 2400, "format 1 streamed: %u events", n);
	CHECK(ts.max_n <= FM_WIN_SIZE && ts.reads > 12, "reads %u, largest %u", ts.reads, ts.max_n);
	test_src_init(&ts, g_smf, g_smf_len, 0);
	CHECK(same_events(2, &ts) > 3 * 2400, "format 1 streamed, looped twice");

	/* format 2 and the long format 0 song */
	smf_head(2, 2, 100);
	trk_begin(); ev_tempo(0, 1000000); ev2(0, 0x90, 60, 100); ev2(100, 0x80, 60, 0); trk_end();
	trk_begin(); ev2(50, 0x90, 62, 100); ev2(100, 0x80, 62, 0); trk_end();
	test_src_init(&ts, g_smf, g_smf_len, 0);
	CHECK(same_events(1, &ts) == 10, "format 2 streamed, looped (4 + all off + 4 + end)");
	smf_head(0, 1, 7);
	trk_begin();
	ev_tempo(0, 333333);
	for (unsigned i = 0; i < 7000; i++)
		ev2(1, i ? -1 : 0xB0, 7, (uint8_t)(i & 0x7F));
	trk_end();
	test_src_init(&ts, g_smf, g_smf_len, 0);
	CHECK(same_events(0, &ts) == 7001, "long song streamed");

	/* a read error ends the song early, but it ends */
	test_src_init(&ts, g_smf, g_smf_len, g_smf_len / 2);
	CHECK(fm_smf_open_src(&g_m, &ts.src, FS_Q8) == FM_SMF_OK, "open with a bad half");
	CHECK(g_m.length_ms > 100000 && g_m.length_ms < 200000 && g_m.read_errs, "bad half: %u ms, %u errors",
			g_m.length_ms, g_m.read_errs);
	test_src_init(&ts, g_smf, g_smf_len, 10);
	CHECK(fm_smf_open_src(&g_m, &ts.src, FS_Q8) == FM_SMF_E_MAGIC, "unreadable header");

	/* a feeder that falls behind: every event still arrives, late */
	smf_head(0, 1, 96);
	trk_begin();
	for (unsigned i = 0; i < 20; i++) {
		ev2(0, 0x90, (uint8_t)(50 + i), 100);
		ev2(1, 0x80, (uint8_t)(50 + i), 0);
	}
	trk_end();
	CHECK(fm_smf_open(&g_m, g_smf, g_smf_len, FS_Q8) == FM_SMF_OK, "open slow");
	{
		static int16_t buf[FM_BLOCK_MAX];
		fm_evplay_t p;
		fm_ev_sink_t sink = fm_evsynth_sink(&g_s);
		midi_setup();
		fm_evplay_init(&p);
		g_pop_calls = 0;
		for (unsigned i = 0; i < 2000 && !p.ended; i++)
			fm_evplay_render(&p, &g_s.opl, &sink, slow_pop, &g_m, buf, FM_BLOCK_MAX);
		CHECK(p.ended && p.notes == 20 && p.starved > 0, "slow feeder: ended %d, %u notes, starved %u",
				p.ended, p.notes, p.starved);
	}
	fm_synth_silence(&g_s);
}

/* ---- bank files ---- */

static uint8_t g_bk[FM_BANK_HDR + 8 * FM_BANK_ENTRY];
static uint32_t g_bk_len;

static void bk_begin(uint8_t flags)
{
	memcpy(g_bk, "FMBK", 4);
	g_bk[4] = 1;
	g_bk[5] = flags;
	g_bk[6] = g_bk[7] = 0;
	g_bk_len = FM_BANK_HDR;
}

static void bk_add(uint8_t kind, uint8_t idx, const fm_patch_t *p, int8_t tr, uint8_t fixed)
{
	uint8_t *e = g_bk + g_bk_len;
	e[0] = kind;
	e[1] = idx;
	memcpy(e + 2, p->r, FM_PATCH_BYTES);
	e[13] = (uint8_t)tr;
	e[14] = fixed;
	e[15] = 0;
	g_bk_len += FM_BANK_ENTRY;
	g_bk[6]++;
}

static void test_bank(void)
{
	static fm_bank_store_t st;
	static fm_instr_t pool[FM_BANK_MAX];
	const fm_patch_t *sine = &g_fm_patches[0].p, *bell = &g_fm_patches[5].p;

	bk_begin(FM_BANK_F_MELODIC_DRUMS);
	bk_add(0, 33, sine, 12, 0);		/* bass, an octave up */
	bk_add(1, 38, bell, 0, 50);		/* snare: bell at note 50 */
	bk_add(1, 45, sine, 0, 40);		/* low tom */
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_bk, g_bk_len) == FM_BANK_OK, "load");
	const fm_instr_t *b33 = fm_bank_instr(&st.b, false, 33), *d38 = fm_bank_instr(&st.b, true, 38);
	const fm_instr_t *d45 = fm_bank_instr(&st.b, true, 45);
	CHECK(st.nmel == 1 && st.nperc == 2 && b33 && b33->transpose == 12 && d38 && d38->fixed == 50 && d45,
			"load: %u %u", st.nmel, st.nperc);
	CHECK(b33 == &pool[0] && d38 == &pool[1] && d45 == &pool[2], "entries packed into the pool in order");
	CHECK(!fm_bank_instr(&st.b, false, 34) && !fm_bank_instr(&st.b, true, 36) && !fm_bank_instr(&st.b, true, 20),
			"absent entries");

	midi_setup();
	fm_synth_program(&g_s, 0, NULL);
	fm_bank_apply(&st, &g_s);
	CHECK(g_s.drums == FM_DRUMS_MELODIC, "flags: drum mode %u", g_s.drums);
	fm_synth_midi(&g_s, 0xC0, 33, 0);
	fm_synth_midi(&g_s, 0x90, 40, 100);
	CHECK(g_s.v[last_voice()].patch == &b33->p && g_s.v[last_voice()].key == 52, "bank program: key %u",
			g_s.v[last_voice()].key);
	fm_synth_midi(&g_s, 0xC1, 0, 0);	/* not in the bank: the piano family's built-in patch */
	fm_synth_midi(&g_s, 0x91, 60, 100);
	CHECK(g_s.v[last_voice()].patch == &g_fm_patches[1].p && g_s.v[last_voice()].key == 60,
			"missing program -> family patch");
	{	/* a fallback bank comes before the family patch, and after the bank */
		static const fm_instr_t fb[128] = {
			[0] = { { { 0x21, 0x21, 0x3F, 0x00, 0xF0, 0xF0, 0x0F, 0x0F, 0x00, 0x00, 0x00 } }, 12, 0, 0 },
			[33] = { { { 0x21, 0x21, 0x3F, 0x00, 0xF0, 0xF0, 0x0F, 0x0F, 0x00, 0x00, 0x00 } }, 0, 0, 0 },
		};
		static const fm_bank_t fbb = { .mel = fb };

		fm_synth_fallback(&g_s, &fbb);
		fm_synth_midi(&g_s, 0x91, 60, 100);
		CHECK(g_s.v[last_voice()].patch == &fb[0].p && g_s.v[last_voice()].key == 72, "missing program -> fallback");
		fm_synth_midi(&g_s, 0x90, 40, 100);
		CHECK(g_s.v[last_voice()].patch == &b33->p, "the bank's own program before the fallback's");
		fm_synth_midi(&g_s, 0xC1, 1, 0);
		fm_synth_midi(&g_s, 0x91, 60, 100);
		CHECK(g_s.v[last_voice()].patch == &g_fm_patches[1].p, "in neither bank -> family patch");
		fm_synth_fallback(&g_s, NULL);
	}
	fm_synth_midi(&g_s, 0x99, 38, 100);
	CHECK(g_s.v[last_voice()].patch == &d38->p && g_s.v[last_voice()].key == 50, "drum 38: key %u",
			g_s.v[last_voice()].key);
	fm_synth_midi(&g_s, 0x99, 40, 100);	/* electric snare: borrows 38 */
	CHECK(g_s.v[last_voice()].patch == &d38->p && g_s.v[last_voice()].key == 50, "drum 40 -> 38");
	fm_synth_midi(&g_s, 0x99, 50, 100);	/* high tom: borrows 45, at its own pitch (62) */
	CHECK(g_s.v[last_voice()].patch == &d45->p && g_s.v[last_voice()].key == 62, "drum 50: key %u",
			g_s.v[last_voice()].key);
	fm_synth_midi(&g_s, 0x99, 42, 100);	/* hi-hat: no stand-in in this bank -> silent */
	fm_synth_midi(&g_s, 0x99, 72, 100);	/* whistle: no drum type -> silent */
	CHECK(fm_synth_active(&g_s) == 5 && g_s.nvoices == FM_VOICES, "silent drums: %u active",
			fm_synth_active(&g_s));
	fm_synth_silence(&g_s);

	/* no percussion flag: rhythm mode as before */
	bk_begin(0);
	bk_add(0, 0, sine, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_bk, g_bk_len) == FM_BANK_OK, "load 2");
	fm_bank_apply(&st, &g_s);
	CHECK(g_s.drums == FM_DRUMS_RHYTHM, "no flag: drum mode %u", g_s.drums);

	/* rhythm mode with bank drums: the patch goes into the drum's slot(s), a
	 * fixed note tunes its channel; drums the bank lacks keep the built-in sound */
	static const fm_patch_t hh = { { 0x0E, 0x11, 0x05, 0x2A, 0xF8, 0xE7, 0x47, 0x36, 0x01, 0x02, 0x07 } };
	static const fm_patch_t kick = { { 0x00, 0x21, 0x0B, 0x08, 0xA8, 0xD6, 0x4C, 0x4F, 0x00, 0x00, 0x08 } };
	bk_begin(0);
	bk_add(1, 42, &hh, 0, 90);
	bk_add(1, 36, &kick, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_bk, g_bk_len) == FM_BANK_OK, "load rhythm bank");
	midi_setup();
	fm_bank_apply(&st, &g_s);
	fm_synth_midi(&g_s, 0xB9, 7, 127);
	unsigned hs = fm_opl_slot_off(7, 0), block, fnum;
	fm_synth_midi(&g_s, 0x99, 38, 127);	/* snare first: built-in, rhythm on */
	unsigned sd_ar = fm_opl_reg(&g_s.opl, 0x60 + fm_opl_slot_off(7, 1));
	unsigned b7 = fm_opl_reg(&g_s.opl, 0xB7), a7 = fm_opl_reg(&g_s.opl, 0xA7);
	fm_synth_midi(&g_s, 0x99, 42, 127);	/* hi-hat: the bank's, operator 0 bytes, at note 90 */
	fm_opl_freq_to_fnum(fm_note_freq_q8(90), &block, &fnum);
	CHECK(fm_opl_reg(&g_s.opl, 0x20 + hs) == 0x0E && fm_opl_reg(&g_s.opl, 0x40 + hs) == 0x05 &&
			fm_opl_reg(&g_s.opl, 0x60 + hs) == 0xF8 && fm_opl_reg(&g_s.opl, 0x80 + hs) == 0x47 &&
			fm_opl_reg(&g_s.opl, 0xE0 + hs) == 0x01 && fm_opl_reg(&g_s.opl, 0xC7) == (0x07 | PAN_BOTH),
			"bank hi-hat slot: %02x %02x", fm_opl_reg(&g_s.opl, 0x20 + hs), fm_opl_reg(&g_s.opl, 0x40 + hs));
	CHECK(fm_opl_reg(&g_s.opl, 0xA7) == (fnum & 0xFF) && (fm_opl_reg(&g_s.opl, 0xB7) & 0x1F) == ((block << 2) | (fnum >> 8)),
			"bank hi-hat pitch %02x %02x", fm_opl_reg(&g_s.opl, 0xA7), fm_opl_reg(&g_s.opl, 0xB7));
	CHECK(fm_opl_reg(&g_s.opl, 0x60 + fm_opl_slot_off(7, 1)) == sd_ar, "hi-hat touched the snare slot");
	fm_synth_midi(&g_s, 0x99, 42, 1);	/* velocity on the bank patch's own TL */
	CHECK((fm_opl_reg(&g_s.opl, 0x40 + hs) & 0x3F) == 63 &&
			(fm_opl_reg(&g_s.opl, 0x40 + hs) & 0xC0) == 0, "hi-hat vel 1: TL %02x", fm_opl_reg(&g_s.opl, 0x40 + hs));
	fm_synth_midi(&g_s, 0x99, 44, 100);	/* pedal hi-hat: borrows 42 */
	CHECK(fm_opl_reg(&g_s.opl, 0x20 + hs) == 0x0E, "pedal hi-hat did not borrow 42");
	fm_synth_midi(&g_s, 0x99, 35, 100);	/* acoustic bass drum: borrows 36, both slots + C6 */
	CHECK(fm_opl_reg(&g_s.opl, 0x20 + fm_opl_slot_off(6, 0)) == 0x00 &&
			fm_opl_reg(&g_s.opl, 0x20 + fm_opl_slot_off(6, 1)) == 0x21 &&
			fm_opl_reg(&g_s.opl, 0x60 + fm_opl_slot_off(6, 1)) == 0xD6 && fm_opl_reg(&g_s.opl, 0xC6) == (0x08 | PAN_BOTH),
			"bank bass drum");
	CHECK(g_s.drum_bank == ((1u << FM_DRUM_HH) | (1u << FM_DRUM_BD)) && g_s.drum_bank_hz == 2,
			"bank drum bits %02x %02x", g_s.drum_bank, g_s.drum_bank_hz);
	/* a bank without drums: the built-in sounds and pitches come back */
	bk_begin(0);
	bk_add(0, 0, sine, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_bk, g_bk_len) == FM_BANK_OK, "load 3");
	fm_bank_apply(&st, &g_s);
	fm_synth_midi(&g_s, 0x99, 42, 127);
	fm_synth_midi(&g_s, 0x99, 36, 127);
	CHECK(fm_opl_reg(&g_s.opl, 0x20 + hs) == 0x01 && fm_opl_reg(&g_s.opl, 0xC7) == PAN_BOTH &&
			fm_opl_reg(&g_s.opl, 0xA7) == a7 && fm_opl_reg(&g_s.opl, 0xB7) == b7 &&
			fm_opl_reg(&g_s.opl, 0xC6) == (0x0C | PAN_BOTH) && g_s.drum_bank == 0 && g_s.drum_bank_hz == 0,
			"built-in drums back: %02x %02x", fm_opl_reg(&g_s.opl, 0x20 + hs), fm_opl_reg(&g_s.opl, 0xA7));
	fm_synth_silence(&g_s);
	fm_synth_rhythm(&g_s, false);

	/* additive patch: velocity on both operators, or (flag) the carrier only */
	static const fm_patch_t add = { { 0x01, 0x01, 0x04, 0x08, 0xF0, 0xF0, 0x00, 0x00, 0, 0, 0x01 } };
	bk_begin(0);
	bk_add(0, 10, &add, 0, 0);
	bk_add(0, 11, &add, 0, 0);
	g_bk[g_bk_len - 1] = FM_INSTR_CARRIER_LEVEL;
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_bk, g_bk_len) == FM_BANK_OK &&
			fm_bank_instr(&st.b, false, 11)->flags == FM_INSTR_CARRIER_LEVEL &&
			fm_bank_instr(&st.b, false, 10)->flags == 0, "load flags");
	midi_setup();
	fm_synth_program(&g_s, 0, NULL);
	fm_synth_cc(&g_s, 1, 7, 127);
	fm_bank_apply(&st, &g_s);
	fm_synth_midi(&g_s, 0xC0, 10, 0);
	fm_synth_midi(&g_s, 0x90, 60, 64);	/* s_att[64] = 16 steps */
	unsigned va = last_voice();
	CHECK(fm_opl_reg(&g_s.opl, vreg(0x40, va, 0)) == 0x04 + 16 &&
			fm_opl_reg(&g_s.opl, vreg(0x40, va, 1)) == 0x08 + 16, "additive: both scaled");
	fm_synth_midi(&g_s, 0xC1, 11, 0);
	fm_synth_midi(&g_s, 0x91, 60, 64);
	unsigned vc = last_voice();
	CHECK(fm_opl_reg(&g_s.opl, vreg(0x40, vc, 0)) == 0x04 &&
			fm_opl_reg(&g_s.opl, vreg(0x40, vc, 1)) == 0x08 + 16, "carrier-level flag: %02x",
			fm_opl_reg(&g_s.opl, vreg(0x40, vc, 0)));
	fm_synth_midi(&g_s, 0xB1, 7, 64);	/* CC7 too, while held */
	CHECK(fm_opl_reg(&g_s.opl, vreg(0x40, vc, 0)) == 0x04 &&
			fm_opl_reg(&g_s.opl, vreg(0x40, vc, 1)) == 0x08 + 32, "carrier-level flag CC7");
	fm_synth_silence(&g_s);

	/* a repeated program replaces the earlier entry, in the same pool slot */
	bk_begin(0);
	bk_add(0, 5, sine, 0, 0);
	bk_add(0, 6, sine, 0, 0);
	bk_add(0, 5, bell, 3, 0);
	CHECK(fm_bank_load(&st, pool, 2, g_bk, g_bk_len) == FM_BANK_OK && st.nmel == 2, "repeat: fits in 2");
	CHECK(fm_bank_instr(&st.b, false, 5) == &pool[0] && pool[0].transpose == 3 &&
			!memcmp(pool[0].p.r, bell->r, FM_PATCH_BYTES), "repeat replaces");

	/* a second bank after the first in one pool; one too big for what is left */
	static fm_bank_store_t st2;
	CHECK(fm_bank_load(&st2, pool + 2, FM_BANK_MAX - 2, g_bk, g_bk_len) == FM_BANK_OK &&
			fm_bank_instr(&st2.b, false, 6) == &pool[3] && fm_bank_instr(&st.b, false, 6) == &pool[1],
			"two banks share a pool");
	CHECK(fm_bank_load(&st2, pool + 2, 1, g_bk, g_bk_len) == FM_BANK_E_FULL && st2.nmel == 0 &&
			!fm_bank_instr(&st2.b, false, 5), "full");

	/* errors leave an empty bank */
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, (const uint8_t *)"FMBX\1\0\0\0", 8) == FM_BANK_E_MAGIC,
			"magic");
	bk_begin(0);
	bk_add(0, 1, sine, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_bk, g_bk_len - 1) == FM_BANK_E_SHORT, "short");
	bk_add(1, 20, sine, 0, 0);		/* drum note out of range */
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_bk, g_bk_len) == FM_BANK_E_ENTRY && st.nmel == 0 &&
			!fm_bank_instr(&st.b, false, 1), "bad entry");
}

/* v2 bank files: chip byte, 4-op entries (two pool entries), OPL3 pan bits */
static uint8_t g_b2[FM_BANK_HDR2 + FM_BANK_MAX * FM_BANK_ENTRY4];	/* room for a bank 4-op throughout */
static uint32_t g_b2_len;

static void b2_begin(uint8_t chip)
{
	memset(g_b2, 0, sizeof(g_b2));
	memcpy(g_b2, "FMBK", 4);
	g_b2[4] = 2;
	g_b2[8] = chip;
	g_b2_len = FM_BANK_HDR2;
}

static void b2_add(uint8_t kind, uint8_t idx, const fm_patch_t *p, const fm_patch_t *p34, int8_t tr,
		uint8_t flags)
{
	uint8_t *e = g_b2 + g_b2_len;
	e[0] = kind;
	e[1] = idx;
	memcpy(e + 2, p->r, FM_PATCH_BYTES);
	if (p34)
		memcpy(e + 2 + FM_PATCH_BYTES, p34->r, FM_PATCH_BYTES);
	e += p34 ? 2 + 2 * FM_PATCH_BYTES : 2 + FM_PATCH_BYTES;
	e[0] = (uint8_t)tr;
	e[1] = 0;
	e[2] = flags;
	g_b2_len += p34 ? FM_BANK_ENTRY4 : FM_BANK_ENTRY;
	g_b2[6]++;
}

static void test_bank_v2(void)
{
	static fm_bank_store_t st;
	static fm_instr_t pool[FM_BANK_MAX];
	fm_bank_hdr_t h;
	fm_patch_t a = g_fm_patches[0].p, b = g_fm_patches[5].p;

	a.r[FM_P_FBCNT] = 0x20 | 0x07;	/* right only, FB 3, additive */
	b.r[FM_P_FBCNT] = 0x10 | 0x01;	/* left only, CNT 1 */

	/* the v1 header reads as OPL2 */
	bk_begin(0);
	bk_add(0, 1, &a, 0, 0);
	CHECK(fm_bank_header(g_bk, g_bk_len, &h) == FM_BANK_OK && h.version == 1 && h.len == FM_BANK_HDR &&
			h.chip == FM_BANK_CHIP_OPL2 && h.count == 1, "v1 header");
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_bk, g_bk_len) == FM_BANK_OK && st.used == 1 &&
			pool[0].p.r[FM_P_FBCNT] == 0x07, "v1: pan bits masked %02x", pool[0].p.r[FM_P_FBCNT]);

	/* an OPL3 bank: a 2-op entry, then a 4-op one */
	b2_begin(FM_BANK_CHIP_OPL3);
	b2_add(0, 7, &a, NULL, 0, 0);
	b2_add(FM_BANK_K_4OP, 9, &a, &b, -12, FM_INSTR_CARRIER_LEVEL | FM_INSTR_4OP);
	CHECK(fm_bank_header(g_b2, g_b2_len, &h) == FM_BANK_OK && h.version == 2 && h.len == FM_BANK_HDR2 &&
			h.chip == FM_BANK_CHIP_OPL3 && h.count == 2 && fm_bank_entry_len(&h, 3) == FM_BANK_ENTRY4 &&
			fm_bank_entry_len(&h, 1) == FM_BANK_ENTRY && fm_bank_entry_len(&h, 4) == 0, "v2 header");
#if FM_OPL3
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_OK, "OPL3 bank loads");
	const fm_instr_t *i7 = fm_bank_instr(&st.b, false, 7), *i9 = fm_bank_instr(&st.b, false, 9);
	CHECK(st.chip == FM_BANK_CHIP_OPL3 && st.nmel == 2 && st.used == 3 && i7 == &pool[0] && i9 == &pool[1],
			"4-op takes two entries: nmel %u used %u", st.nmel, st.used);
	CHECK(i7->flags == 0 && i7->p.r[FM_P_FBCNT] == 0x27, "2-op keeps its pan bits: %02x", i7->p.r[FM_P_FBCNT]);
	CHECK(i9->flags == (FM_INSTR_CARRIER_LEVEL | FM_INSTR_4OP) && i9->transpose == -12 &&
			!memcmp(i9->p.r, a.r, FM_PATCH_BYTES) && !memcmp(i9[1].p.r, b.r, FM_PATCH_BYTES) &&
			i9[1].flags == 0, "4-op: halves and flags %02x", i9->flags);
	/* a stray 4-op flag on a 2-op entry is dropped */
	b2_begin(FM_BANK_CHIP_OPL3);
	b2_add(0, 7, &a, NULL, 0, FM_INSTR_4OP);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_OK && pool[0].flags == 0,
			"2-op entry cannot claim 4-op");
	/* a repeat of another size moves to fresh entries */
	b2_begin(FM_BANK_CHIP_OPL3);
	b2_add(0, 7, &a, NULL, 0, 0);
	b2_add(FM_BANK_K_4OP, 7, &b, &a, 0, 0);
	b2_add(FM_BANK_K_4OP, 7, &a, &b, 5, 0);	/* same size: same place */
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_OK && st.nmel == 1 && st.used == 3 &&
			fm_bank_instr(&st.b, false, 7) == &pool[1] && pool[1].transpose == 5 &&
			!memcmp(pool[2].p.r, b.r, FM_PATCH_BYTES), "repeat 2-op -> 4-op: used %u", st.used);
	CHECK(fm_bank_load(&st, pool, 2, g_b2, g_b2_len) == FM_BANK_E_FULL && st.used == 0, "4-op needs two");
	/* a 4-op percussion entry */
	b2_begin(FM_BANK_CHIP_OPL3);
	b2_add(FM_BANK_K_4OP | FM_BANK_K_PERC, 38, &a, &b, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_OK && st.nperc == 1 &&
			(fm_bank_instr(&st.b, true, 38)->flags & FM_INSTR_4OP), "4-op drum");
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len - 1) == FM_BANK_E_SHORT && st.used == 0,
			"4-op truncated");
#else
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_E_CHIP && st.nmel == 0,
			"OPL3 bank refused without OPL3");
#endif
	/* an OPL2 v2 bank: pan bits masked, no 4-op entries */
	b2_begin(FM_BANK_CHIP_OPL2);
	b2_add(0, 7, &a, NULL, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_OK && st.chip == FM_BANK_CHIP_OPL2 &&
			pool[0].p.r[FM_P_FBCNT] == 0x07, "OPL2 v2: pan masked");
	b2_add(FM_BANK_K_4OP, 9, &a, &b, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_E_ENTRY && st.nmel == 0,
			"4-op in an OPL2 bank");
	/* unknown chips, versions, short headers */
	b2_begin(1);	/* dual OPL2 */
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_E_CHIP, "dual OPL2 refused");
	b2_begin(FM_BANK_CHIP_OPL2);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, FM_BANK_HDR2 - 1) == FM_BANK_E_MAGIC, "short v2 header");
	g_b2[4] = 3;
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_E_MAGIC, "version 3");
	b2_begin(FM_BANK_CHIP_OPL2);
	b2_add(4, 1, &a, NULL, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_E_ENTRY, "unknown kind");
}

#if FM_OPL3
/* the MIDI synth on OPL3: 18 voices, 4-op instruments on channel pairs, pan */
/* a bank fed in pieces loads exactly as the whole image does: the same
 * result code, the same store, the same pool -- whatever the piece size */
static int stream_same(const uint8_t *img, uint32_t len, unsigned cap)
{
	static fm_bank_store_t st, st2;
	static fm_instr_t pool[2u * FM_BANK_MAX], pool2[2u * FM_BANK_MAX];	/* any cap a test passes */
	static const unsigned sizes[] = { 1, 2, 3, 5, 7, 16, 27 };
	int rc;

	memset(pool, 0, sizeof(pool));
	rc = fm_bank_load(&st, pool, cap, img, len);
	for (unsigned z = 0; z < sizeof(sizes) / sizeof(sizes[0]); z++) {
		fm_bank_rx_t rx;
		int rc2;

		memset(pool2, 0, sizeof(pool2));
		fm_bank_begin(&rx, &st2, pool2, cap);
		for (uint32_t at = 0; at < len; at += sizes[z])
			(void)fm_bank_feed(&rx, img + at, len - at < sizes[z] ? len - at : sizes[z]);
		rc2 = fm_bank_end(&rx);
		if (rc2 != rc || memcmp(st.mel_ix, st2.mel_ix, sizeof(st.mel_ix)) ||
				memcmp(st.perc_ix, st2.perc_ix, sizeof(st.perc_ix)) || st.flags != st2.flags ||
				st.chip != st2.chip || st.nmel != st2.nmel || st.nperc != st2.nperc ||
				st.used != st2.used || memcmp(pool, pool2, st.used * sizeof(pool[0])) ||
				st2.b.pool != pool2 || st2.b.mel_ix != st2.mel_ix || st2.b.perc_ix != st2.perc_ix) {
			printf("  pieces of %u: rc %d / %d, used %u / %u\n", sizes[z], rc, rc2, st.used, st2.used);
			return 0;
		}
	}
	return 1;
}

/* a bank 4-op throughout: 175 instruments in 350 pool entries, the most any
 * bank can need. It loads where FM_BANK_SLOTS_MAX has room (the OPL3
 * default), and is refused whole where it does not (a build set to 175) */
static void test_bank_full_4op(void)
{
	static fm_bank_store_t st;
	static fm_instr_t pool[2u * FM_BANK_MAX + 1u];	/* one more than any bank needs */
	const fm_patch_t *sine = &g_fm_patches[0].p, *bell = &g_fm_patches[5].p;
	const unsigned full = 2u * FM_BANK_MAX;
	int rc;

	b2_begin(FM_BANK_CHIP_OPL3);
	for (unsigned i = 0; i < 128u; i++)
		b2_add(FM_BANK_K_4OP, (uint8_t)i, sine, bell, (int8_t)(i & 7u), 0);
	for (unsigned i = 0; i < FM_PERC_COUNT; i++)
		b2_add(FM_BANK_K_4OP | FM_BANK_K_PERC, (uint8_t)(FM_PERC_FIRST + i), bell, sine, 0, 0);
	rc = fm_bank_load(&st, pool, full + 1u, g_b2, g_b2_len);
#if FM_BANK_SLOTS_MAX >= 2u * (128u + FM_PERC_COUNT)
	CHECK(rc == FM_BANK_OK && st.used == full && st.nmel == 128 && st.nperc == FM_PERC_COUNT,
			"full 4-op bank: rc %d used %u nmel %u nperc %u", rc, st.used, st.nmel, st.nperc);
	/* each instrument reaches its own pair, the drums' past entry 255 */
	unsigned bad = 0;
	for (unsigned i = 0; i < 128u; i++) {
		const fm_instr_t *ins = fm_bank_instr(&st.b, false, i);
		bad += ins != &pool[2u * i] || !(ins->flags & FM_INSTR_4OP) || ins->transpose != (int8_t)(i & 7u);
	}
	for (unsigned i = 0; i < FM_PERC_COUNT; i++) {
		const fm_instr_t *ins = fm_bank_instr(&st.b, true, FM_PERC_FIRST + i);
		bad += ins != &pool[256u + 2u * i] || !(ins->flags & FM_INSTR_4OP) ||
				memcmp(ins[1].p.r, sine->r, FM_PATCH_BYTES) != 0;
	}
	CHECK(bad == 0 && st.perc_ix[FM_PERC_COUNT - 1] == full - 1u, "full 4-op bank: %u misplaced", bad);
	/* the caller's pool still bounds it: one entry short refuses it whole */
	CHECK(fm_bank_load(&st, pool, full - 1u, g_b2, g_b2_len) == FM_BANK_E_FULL && st.used == 0 &&
			st.nmel == 0, "full 4-op bank, pool one short");
	CHECK(stream_same(g_b2, g_b2_len, full), "full 4-op bank in pieces");
#else
	CHECK(rc == FM_BANK_E_FULL && st.used == 0 && st.nmel == 0,
			"full 4-op bank past FM_BANK_SLOTS_MAX %u: rc %d", (unsigned)FM_BANK_SLOTS_MAX, rc);
#endif
}

static void test_bank_stream(void)
{
	const fm_patch_t *sine = &g_fm_patches[0].p, *bell = &g_fm_patches[5].p;
	fm_bank_rx_t rx;
	static fm_bank_store_t st;
	static fm_instr_t pool[FM_BANK_MAX];

	bk_begin(FM_BANK_F_MELODIC_DRUMS);
	bk_add(0, 33, sine, 12, 0);
	bk_add(1, 38, bell, 0, 50);
	bk_add(1, 45, sine, 0, 40);
	bk_add(0, 33, bell, -5, 0);		/* a repeat */
	CHECK(stream_same(g_bk, g_bk_len, FM_BANK_MAX), "v1");
	for (uint32_t n = 0; n < g_bk_len; n++)	/* cut anywhere: magic or short */
		CHECK(stream_same(g_bk, n, FM_BANK_MAX), "v1 cut at %u", (unsigned)n);
	CHECK(stream_same(g_bk, g_bk_len, 2), "v1 full");
	uint8_t pad[sizeof(g_bk) + 1];
	memcpy(pad, g_bk, g_bk_len);
	pad[g_bk_len] = 0xEE;			/* a byte past the last entry is ignored */
	CHECK(stream_same(pad, g_bk_len + 1, FM_BANK_MAX), "v1 padded");
	fm_bank_begin(&rx, &st, pool, FM_BANK_MAX);
	CHECK(fm_bank_feed(&rx, pad, g_bk_len + 1) == FM_BANK_OK && fm_bank_end(&rx) == FM_BANK_OK &&
			st.nmel == 1 && st.nperc == 2, "padding loads");
	bk_add(1, 20, sine, 0, 0);		/* bad drum note */
	CHECK(stream_same(g_bk, g_bk_len, FM_BANK_MAX), "v1 bad entry");
	g_bk[4] = 3;				/* unknown version */
	CHECK(stream_same(g_bk, g_bk_len, FM_BANK_MAX), "bad version");

	/* an error sticks, and the store is already empty when it does */
	bk_begin(0);
	bk_add(0, 1, sine, 0, 0);
	g_bk[FM_BANK_HDR] = 0x40;		/* not a kind */
	fm_bank_begin(&rx, &st, pool, FM_BANK_MAX);
	CHECK(fm_bank_feed(&rx, g_bk, FM_BANK_HDR + 1) == FM_BANK_E_ENTRY && st.used == 0 &&
			fm_bank_feed(&rx, g_bk, 3) == FM_BANK_E_ENTRY && fm_bank_end(&rx) == FM_BANK_E_ENTRY,
			"sticky error");

	b2_begin(FM_BANK_CHIP_OPL3);
	b2_add(0, 7, sine, NULL, 0, 0);
	b2_add(FM_BANK_K_4OP, 9, sine, bell, -12, FM_INSTR_4OP);
	b2_add(FM_BANK_K_PERC | FM_BANK_K_4OP, 40, bell, sine, 0, 0);
	b2_add(0, 9, bell, NULL, 3, 0);		/* a repeat of another size: fresh entries */
	CHECK(stream_same(g_b2, g_b2_len, FM_BANK_MAX), "v2");
	for (uint32_t n = 0; n < g_b2_len; n++)
		CHECK(stream_same(g_b2, n, FM_BANK_MAX), "v2 cut at %u", (unsigned)n);
	CHECK(stream_same(g_b2, g_b2_len, 4), "v2 full");
	b2_begin(7);				/* unknown chip */
	b2_add(0, 7, sine, NULL, 0, 0);
	CHECK(stream_same(g_b2, g_b2_len, FM_BANK_MAX), "v2 bad chip");
	b2_begin(FM_BANK_CHIP_OPL2);		/* v2, OPL2: a 4-op kind is not one */
	b2_add(FM_BANK_K_4OP, 9, sine, bell, 0, 0);
	CHECK(stream_same(g_b2, g_b2_len, FM_BANK_MAX), "v2 OPL2 4-op");
}

#if FM_SYNTH_CHIPS > 1
/* chip k's register for voice i (its channel there) */
static uint8_t chip_reg(unsigned i, unsigned base)
{
	unsigned c = i % FM_OPL_CHANNELS;
	return fm_opl_reg(fm_synth_chip(&g_s, i / FM_OPL_CHANNELS),
			(uint16_t)(fm_opl_chan_bank(c) + base + c % FM_OPL_CHANNELS_BANK));
}

/* FM_SYNTH_CHIPS chips: every chip's voices taken before a steal (4-op and
 * 2-op), the pairable channels still kept free on each, rhythm mode on chip
 * 0 alone, the chip-wide settings on all, and the render the chips' sum */
static void test_multichip(void)
{
	static fm_bank_store_t st;
	static fm_instr_t pool[FM_BANK_MAX];
	static fm_synth_t a, b;
	static int16_t buf[2 * FM_BLOCK_MAX], ba[2 * FM_BLOCK_MAX], bb[2 * FM_BLOCK_MAX];
	const unsigned four_max = FM_SYNTH_CHIPS * 6u;
	fm_patch_t org = g_fm_patches[2].p;	/* organ: sustains */
	unsigned i, k, per[FM_SYNTH_CHIPS], bad;

	CHECK(fm_synth_chip(&g_s, 0) == &g_s.opl && fm_synth_chip(&g_s, FM_SYNTH_CHIPS) == NULL, "chip()");

	/* no chip an OPL3 until the first note; then every one */
	midi_setup();
	for (k = 0, bad = 0; k < FM_SYNTH_CHIPS; k++)
		bad += fm_opl_opl3(fm_synth_chip(&g_s, k)) || fm_opl_reg(fm_synth_chip(&g_s, k), 0x01) != 0x20;
	CHECK(bad == 0, "init: %u chips wrong", bad);
	fm_synth_midi(&g_s, 0x90, 60, 100);
	for (k = 0, bad = 0; k < FM_SYNTH_CHIPS; k++)
		bad += !fm_opl_opl3(fm_synth_chip(&g_s, k));
	CHECK(bad == 0, "first note: %u chips not OPL3", bad);

	/* 4-op: six pairs a chip, every one taken before a steal */
	b2_begin(FM_BANK_CHIP_OPL3);
	b2_add(FM_BANK_K_4OP, 1, &org, &org, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_OK, "load");
	midi_setup();
	fm_synth_program(&g_s, 0, NULL);
	fm_bank_apply(&st, &g_s);
	fm_synth_midi(&g_s, 0xC0, 1, 0);
	for (i = 0; i < four_max; i++)
		fm_synth_note_on(&g_s, 0, 40 + i, 100);
	render(buf, FM_BLOCK_MAX);
	memset(per, 0, sizeof(per));
	for (i = 0, bad = 0; i < FM_VOICES; i++)
		if (g_s.v[i].keyed) {
			per[i / FM_OPL_CHANNELS]++;
			/* the pair bit is set on the voice's own chip */
			bad += !g_s.v[i].patch34 || !((fm_opl_reg(fm_synth_chip(&g_s, i / FM_OPL_CHANNELS), FM_OPL_R_4OP) >>
					(i % 9u + (i % FM_OPL_CHANNELS >= 9u ? 3u : 0u))) & 1u);
		}
	CHECK(g_s.steals == 0 && fm_synth_keyed(&g_s) == four_max && bad == 0,
			"%u 4-op notes: %u steals, %u keyed, %u bad", four_max, g_s.steals, fm_synth_keyed(&g_s), bad);
	for (k = 0; k < FM_SYNTH_CHIPS; k++)
		CHECK(per[k] == 6, "chip %u: %u 4-op voices", k, per[k]);
	fm_synth_note_on(&g_s, 0, 100, 100);
	CHECK(g_s.steals == 1 && voice_of(0, 40) == FM_VOICES, "4-op note %u: %u steals", four_max + 1, g_s.steals);
	fm_synth_silence(&g_s);

	/* 2-op: the channels that cannot pair first, on every chip (chip 0's 6-8
	 * after the unpaired ones: rhythm mode would take them) */
	midi_setup();
	fm_synth_program(&g_s, 0, &org);
	for (i = 0; i < 3u * (2u * FM_SYNTH_CHIPS - 1u); i++)
		fm_synth_note_on(&g_s, 0, 40 + i, 100);
	for (i = 0, bad = 0; i < FM_VOICES; i++) {
		unsigned c = i % FM_OPL_CHANNELS;
		if (g_s.v[i].keyed && !(c >= 15u || (c >= 6u && c < 9u && i >= FM_OPL_CHANNELS)))
			bad++;
	}
	CHECK(bad == 0 && g_s.steals == 0, "2-op: %u notes on pairable channels", bad);
	/* then every voice of every chip, then a steal */
	for (i = 3u * (2u * FM_SYNTH_CHIPS - 1u); i < FM_VOICES; i++)
		fm_synth_note_on(&g_s, 0, 40 + i, 100);
	CHECK(fm_synth_keyed(&g_s) == FM_VOICES && g_s.steals == 0, "2-op: %u keyed, %u steals",
			fm_synth_keyed(&g_s), g_s.steals);
	fm_synth_note_on(&g_s, 0, 120, 100);
	CHECK(g_s.steals == 1, "2-op note %u: %u steals", FM_VOICES + 1, g_s.steals);
	fm_synth_silence(&g_s);

	/* rhythm mode: chip 0's 6-8 only; the other chips keep every voice */
	midi_setup();
	fm_synth_program(&g_s, 0, &org);
	fm_synth_rhythm(&g_s, true);
	for (k = 1, bad = 0; k < FM_SYNTH_CHIPS; k++)
		bad += (fm_opl_reg(fm_synth_chip(&g_s, k), 0xBD) & FM_RHY_ON) != 0;
	CHECK(g_s.nvoices == FM_VOICES - 3u && (fm_opl_reg(&g_s.opl, 0xBD) & FM_RHY_ON) && bad == 0,
			"rhythm: %u voices, %u other chips in rhythm mode", g_s.nvoices, bad);
	for (i = 0; i < FM_VOICES - 3u; i++)
		fm_synth_note_on(&g_s, 0, 30 + i, 100);
	for (i = 6, bad = 0; i < 9u; i++)
		bad += g_s.v[i].keyed;
	CHECK(bad == 0 && g_s.steals == 0 && fm_synth_keyed(&g_s) == FM_VOICES - 3u,
			"rhythm: %u keyed, %u steals, %u on drum channels", fm_synth_keyed(&g_s), g_s.steals, bad);
	fm_synth_silence(&g_s);

	/* stereo and the DC blocker reach every chip; the render is their sum */
	midi_setup();
	fm_synth_stereo(&g_s, true);
	fm_synth_dc_block(&g_s, true);
	for (k = 0, bad = 0; k < FM_SYNTH_CHIPS; k++)
		bad += !fm_opl_stereo_on(fm_synth_chip(&g_s, k)) ||
				fm_opl_dc_block_on(fm_synth_chip(&g_s, k)) != fm_opl_dc_block_on(&g_s.opl);
	CHECK(bad == 0 && fm_synth_out_ch(&g_s) == 2u, "stereo / DC blocker: %u chips differ", bad);
	/* off for the sum: a silenced chip's blocker still puts out its mean */
	fm_synth_dc_block(&g_s, false);
	fm_synth_program(&g_s, 0, &org);
	for (i = 0; i < FM_VOICES; i++)
		fm_synth_note_on(&g_s, 0, 36 + i, 127);
	render(buf, FM_BLOCK_MAX);
	a = g_s;
	b = g_s;
	fm_opl_silence(&a.opl);		/* a: the other chips alone */
	for (k = 1; k < FM_SYNTH_CHIPS; k++)
		fm_opl_silence(fm_synth_chip(&b, k));	/* b: chip 0 alone */
	fm_synth_render(&g_s, buf, FM_BLOCK_MAX);
	fm_synth_render(&a, ba, FM_BLOCK_MAX);
	fm_synth_render(&b, bb, FM_BLOCK_MAX);
	int peak_a = 0, peak_b = 0;
	for (i = 0, bad = 0; i < 2u * FM_BLOCK_MAX; i++) {
		int32_t sum = (int32_t)ba[i] + bb[i];
		sum = sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum;
		bad += buf[i] != sum;
		peak_a = abs(ba[i]) > peak_a ? abs(ba[i]) : peak_a;
		peak_b = abs(bb[i]) > peak_b ? abs(bb[i]) : peak_b;
	}
	CHECK(bad == 0 && peak_a > 0 && peak_b > 0, "render: %u samples not the chips' sum (peaks %d, %d)",
			bad, peak_a, peak_b);

	/* a fresh set of chips: all of them, stereo and the blocker kept */
	fm_synth_dc_block(&g_s, true);
	fm_synth_chips_reset(&g_s);
	for (k = 0, bad = 0; k < FM_SYNTH_CHIPS; k++)
		bad += fm_opl_opl3(fm_synth_chip(&g_s, k)) || !fm_opl_stereo_on(fm_synth_chip(&g_s, k)) ||
				fm_opl_dc_block_on(fm_synth_chip(&g_s, k)) != fm_opl_dc_block_on(&g_s.opl) ||
				chip_reg(k * FM_OPL_CHANNELS, 0xB0) != 0;
	CHECK(bad == 0 && fm_synth_keyed(&g_s) == 0, "chips_reset: %u chips not fresh", bad);
	fm_synth_stereo(&g_s, false);
	fm_synth_dc_block(&g_s, false);
}
#endif

static void test_opl3_synth(void)
{
	static fm_bank_store_t st;
	static fm_instr_t pool[FM_BANK_MAX];
	static int16_t buf[2 * FM_BLOCK_MAX];
	fm_patch_t org = g_fm_patches[2].p, h1, h2, left;
	unsigned v, i;

	/* the chip stays an OPL2 until the first note (a capture may follow init) */
	midi_setup();
	CHECK(!fm_opl_opl3(&g_s.opl), "NEW set at init");
	fm_synth_drum(&g_s, FM_DRUM_BD, 100);		/* drums alone: no */
	fm_synth_rhythm(&g_s, true);
	CHECK(!fm_opl_opl3(&g_s.opl) && (fm_opl_reg(&g_s.opl, 0xC6) & 0x30) == 0x30,
			"rhythm: NEW %d, C6 %02x", fm_opl_opl3(&g_s.opl), fm_opl_reg(&g_s.opl, 0xC6));
	fm_synth_rhythm(&g_s, false);
	fm_synth_midi(&g_s, 0x90, 60, 100);
	CHECK(fm_opl_opl3(&g_s.opl), "NEW not set by a note");
	/* 2-op notes keep the pairable channels free: the second bank's 6-8 first */
	CHECK(last_voice() == 15, "first note on channel %u", last_voice());

	/* every voice (18 a chip), then stealing */
	midi_setup();
	fm_synth_program(&g_s, 0, &org);
	for (i = 0; i < FM_VOICES; i++)
		fm_synth_note_on(&g_s, 0, 40 + i, 100);
	render(buf, FM_BLOCK_MAX);
	CHECK(fm_synth_active(&g_s) == FM_VOICES && g_s.steals == 0, "every voice: %u active, %u steals",
			fm_synth_active(&g_s), g_s.steals);
	fm_synth_note_on(&g_s, 0, 90, 100);
	CHECK(g_s.steals == 1 && voice_of(0, 40) == FM_VOICES, "one more note: %u steals", g_s.steals);
	fm_synth_silence(&g_s);

	/* a bank: program 1 is 4-op, algorithm 3 (CNT 1, 1: op1 + op2->op3 + op4) */
	h1 = org;
	h2 = org;
	h1.r[FM_P_FBCNT] = 0x01 | (5 << 1);
	h2.r[FM_P_FBCNT] = 0x01;
	h2.r[FM_P_MCHAR] = 0x24;		/* tell the halves apart */
	h1.r[FM_P_MKSLTL] = 0x05;
	h1.r[FM_P_CKSLTL] = 0x06;
	h2.r[FM_P_MKSLTL] = 0x07;
	h2.r[FM_P_CKSLTL] = 0x08;
	left = org;
	left.r[FM_P_FBCNT] = (uint8_t)((org.r[FM_P_FBCNT] & 0x0F) | 0x10);	/* its own pan: left */
	b2_begin(FM_BANK_CHIP_OPL3);
	b2_add(0, 0, &org, NULL, 0, 0);
	b2_add(FM_BANK_K_4OP, 1, &h1, &h2, 0, 0);
	b2_add(0, 2, &left, NULL, 0, 0);
	CHECK(fm_bank_load(&st, pool, FM_BANK_MAX, g_b2, g_b2_len) == FM_BANK_OK, "load");
	midi_setup();
	fm_synth_program(&g_s, 0, NULL);
	fm_bank_apply(&st, &g_s);
	fm_synth_midi(&g_s, 0xC0, 1, 0);
	fm_synth_midi(&g_s, 0x90, 60, 64);		/* s_att[64] = 16 steps */
	v = last_voice();
	CHECK(v % 9 < 3 && g_s.v[v].patch34 && (fm_opl_reg(&g_s.opl, FM_OPL_R_4OP) >> (v % 9 + (v >= 9 ? 3 : 0)) & 1),
			"4-op voice %u, 0x104 %02x", v, fm_opl_reg(&g_s.opl, FM_OPL_R_4OP));
	CHECK(fm_opl_reg(&g_s.opl, vreg(0x20, v + 3, 0)) == 0x24 &&
			fm_opl_reg(&g_s.opl, (uint16_t)(fm_opl_chan_bank(v) + 0xC0 + v % 9)) == (0x0B | 0x30) &&
			fm_opl_reg(&g_s.opl, (uint16_t)(fm_opl_chan_bank(v) + 0xC3 + v % 9)) == (0x01 | 0x30),
			"4-op halves / C0");
	/* velocity on the heard operators of algorithm 3: op1, op3, op4, not op2 */
	CHECK(fm_opl_reg(&g_s.opl, vreg(0x40, v, 0)) == 0x05 + 16 && fm_opl_reg(&g_s.opl, vreg(0x40, v, 1)) == 0x06 &&
			fm_opl_reg(&g_s.opl, vreg(0x40, v + 3, 0)) == 0x07 + 16 &&
			fm_opl_reg(&g_s.opl, vreg(0x40, v + 3, 1)) == 0x08 + 16, "4-op levels %02x %02x %02x %02x",
			fm_opl_reg(&g_s.opl, vreg(0x40, v, 0)), fm_opl_reg(&g_s.opl, vreg(0x40, v, 1)),
			fm_opl_reg(&g_s.opl, vreg(0x40, v + 3, 0)), fm_opl_reg(&g_s.opl, vreg(0x40, v + 3, 1)));
	fm_synth_midi(&g_s, 0xB0, 7, 64);		/* CC7 relevels all four */
	CHECK(fm_opl_reg(&g_s.opl, vreg(0x40, v, 0)) == 0x05 + 32 && fm_opl_reg(&g_s.opl, vreg(0x40, v, 1)) == 0x06 &&
			fm_opl_reg(&g_s.opl, vreg(0x40, v + 3, 1)) == 0x08 + 32, "4-op CC7");
	render(buf, FM_BLOCK_MAX);
	CHECK(fm_synth_active(&g_s) == 1 && peak_of(buf, FM_BLOCK_MAX) > 100, "4-op voice silent");
	fm_synth_midi(&g_s, 0x90, 60, 64);		/* retrigger: the same pair */
	CHECK(last_voice() == v && g_s.steals == 0, "4-op retrigger: voice %u", last_voice());
	fm_synth_midi(&g_s, 0x80, 60, 0);
	CHECK(!g_s.v[v].keyed && !(fm_opl_reg(&g_s.opl, (uint16_t)(fm_opl_chan_bank(v) + 0xB0 + v % 9)) & 0x20),
			"4-op note off");
	fm_synth_silence(&g_s);

#if FM_SYNTH_CHIPS == 1	/* one chip's six pairs; test_multichip has more chips */
	/* six pairs: six 4-op notes, the seventh steals the oldest pair; 2-op notes
	 * meanwhile take the six channels that cannot pair, leaving the pairs be */
	midi_setup();
	fm_synth_program(&g_s, 0, NULL);
	fm_bank_apply(&st, &g_s);
	fm_synth_midi(&g_s, 0xC0, 1, 0);
	for (i = 0; i < 6; i++)
		fm_synth_midi(&g_s, 0x90, (uint8_t)(50 + i), 100);
	CHECK(fm_opl_reg(&g_s.opl, FM_OPL_R_4OP) == 0x3F && g_s.steals == 0, "six pairs: 0x104 %02x",
			fm_opl_reg(&g_s.opl, FM_OPL_R_4OP));
	fm_synth_midi(&g_s, 0xC1, 0, 0);
	for (i = 0; i < 6; i++)
		fm_synth_midi(&g_s, 0x91, (uint8_t)(70 + i), 100);
	render(buf, FM_BLOCK_MAX);
	CHECK(fm_opl_reg(&g_s.opl, FM_OPL_R_4OP) == 0x3F && g_s.steals == 0 && fm_synth_active(&g_s) == 12,
			"2-op beside pairs: %u active, %u steals", fm_synth_active(&g_s), g_s.steals);
	v = voice_of(0, 50);
	fm_synth_midi(&g_s, 0x90, 60, 100);
	CHECK(g_s.steals == 1 && voice_of(0, 50) == FM_VOICES && last_voice() == v &&
			fm_opl_reg(&g_s.opl, FM_OPL_R_4OP) == 0x3F, "7th 4-op note took voice %u (want %u)", last_voice(), v);
	/* a 2-op note with every channel held steals the oldest -- a pair, now 2-op */
	fm_synth_midi(&g_s, 0x91, 80, 100);
	v = voice_of(0, 51);
	CHECK(v == FM_VOICES && g_s.steals == 2 && fm_opl_reg(&g_s.opl, FM_OPL_R_4OP) != 0x3F &&
			!g_s.v[last_voice()].patch34, "2-op note broke a pair: 0x104 %02x", fm_opl_reg(&g_s.opl, FM_OPL_R_4OP));
	fm_synth_silence(&g_s);
#endif

	/* pan: CC10 in three zones, followed while notes sound; an instrument's own pan wins */
	midi_setup();
	fm_synth_stereo(&g_s, true);
	fm_synth_midi(&g_s, 0xB0, 10, 0);
	fm_synth_midi(&g_s, 0x90, 69, 127);
	v = last_voice();
	CHECK((fm_opl_reg(&g_s.opl, (uint16_t)(fm_opl_chan_bank(v) + 0xC0 + v % 9)) & 0x30) == 0x10, "CC10 0: left");
	render(buf, FM_BLOCK_MAX);
	render(buf, FM_BLOCK_MAX);
	{
		int pl = 0, pr = 0;
		for (i = 0; i < FM_BLOCK_MAX; i++) {
			if (abs(buf[2 * i]) > pl) pl = abs(buf[2 * i]);
			if (abs(buf[2 * i + 1]) > pr) pr = abs(buf[2 * i + 1]);
		}
		CHECK(pl > 1000 && pr == 0, "left-panned note: L %d R %d", pl, pr);
	}
	fm_synth_midi(&g_s, 0xB0, 10, 64);
	CHECK((fm_opl_reg(&g_s.opl, (uint16_t)(fm_opl_chan_bank(v) + 0xC0 + v % 9)) & 0x30) == 0x30, "CC10 64: both");
	fm_synth_midi(&g_s, 0xB0, 10, 127);
	CHECK((fm_opl_reg(&g_s.opl, (uint16_t)(fm_opl_chan_bank(v) + 0xC0 + v % 9)) & 0x30) == 0x20, "CC10 127: right");
	fm_synth_program(&g_s, 1, NULL);
	fm_bank_apply(&st, &g_s);
	fm_synth_midi(&g_s, 0xC1, 2, 0);
	fm_synth_midi(&g_s, 0x91, 69, 127);
	v = last_voice();
	fm_synth_midi(&g_s, 0xB1, 10, 127);
	CHECK((fm_opl_reg(&g_s.opl, (uint16_t)(fm_opl_chan_bank(v) + 0xC0 + v % 9)) & 0x30) == 0x10,
			"instrument pan overridden by CC10");
	fm_synth_silence(&g_s);
	fm_synth_stereo(&g_s, false);
}
#endif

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

	/* seek: back to the start, skip silently to 0.5 s. The note keyed at 0
	 * is still keyed there, and starts its attack when rendering resumes */
	fm_opl_init(&g_o, FS_Q8);
	fm_dro_rewind(&d);
	CHECK(fm_evplay_skip(&d.play, &g_o, NULL, fm_dro_pop, &d, FS / 2, 1000), "skip to 0.5 s");
	CHECK(d.play.frames == FS / 2 && (fm_opl_reg(&g_o, 0xB0) & 0x20), "skip: at %u, keyed %d",
			d.play.frames, (fm_opl_reg(&g_o, 0xB0) & 0x20) != 0);
	fm_dro_render(&d, &g_o, buf, FS / 4);
	CHECK(fabs(pitch(buf + FS / 8, FS / 8) - 580.0 * 49716.0 / 65536.0) < 0.5, "pitch after skip");
	CHECK(d.play.frames == FS * 3 / 4, "render after skip: at %u", d.play.frames);
	/* skipped over the key on and the key off: the note never sounds */
	fm_opl_init(&g_o, FS_Q8);
	fm_dro_rewind(&d);
	CHECK(fm_evplay_skip(&d.play, &g_o, NULL, fm_dro_pop, &d, FS * 11 / 10, 1000), "skip to 1.1 s");
	fm_dro_render(&d, &g_o, buf, FS / 10);
	CHECK(peak_of(buf, FS / 10) == 0, "a note skipped over sounds");
	/* past the end: ends there, frames stop at the length */
	fm_dro_rewind(&d);
	CHECK(fm_evplay_skip(&d.play, &g_o, NULL, fm_dro_pop, &d, 10 * FS, 1000), "skip past the end");
	CHECK(d.play.ended && d.play.frames == 13 * FS / 10, "past the end: ended %d at %u",
			d.play.ended, d.play.frames);
}

/* ---- frame width: fm_opl_out_ch() is the only authority (both builds) ---- */

/* fm_opl_render() writes fm_opl_out_ch() samples per frame -- no more. An
 * OPL2-only build (FM_OPL3=0) has no panning, so fm_opl_stereo() is a no-op
 * there and the width stays 1 even after stereo was asked for. A caller that
 * instead trusts its own "I asked for -s" flag reads past what was rendered:
 * tools/render/dro_render.c and tools/render/mid_render.c did exactly that and wrote the
 * uninitialised tail of their block buffer into the WAV as audio. The
 * equivalent check in test_opl3_stereo() is behind #if FM_OPL3 and so could
 * never catch it; this one runs in both builds. */
static void test_out_ch_contract(void)
{
	enum { N = FM_BLOCK_MAX, GUARD = 0x5A5A };
	int16_t buf[2 * N];
	unsigned och, i, touched = 0;

	fm_opl_init(&g_o, FS_Q8);
	CHECK(fm_opl_out_ch(&g_o) == 1, "default must be mono, out_ch %u",
			fm_opl_out_ch(&g_o));
	fm_opl_stereo(&g_o, true);
	och = fm_opl_out_ch(&g_o);
#if FM_OPL3
	CHECK(och == 2, "OPL3 build must honour stereo, out_ch %u", och);
#else
	CHECK(och == 1, "OPL2-only build has no panning, out_ch %u", och);
#endif
	opl_sine(&g_o, 0x244, 4, 0x00);
	for (i = 0; i < 2u * N; i++)
		buf[i] = (int16_t)GUARD;
	fm_opl_render(&g_o, buf, N);
	/* the frames asked for were filled (silence would still overwrite GUARD) */
	for (i = 0; i < och * N; i++)
		if (buf[i] != (int16_t)GUARD) touched++;
	CHECK(touched > 0, "fm_opl_render filled none of the first %u samples", och * N);
	/* and nothing beyond them was touched */
	for (i = och * N; i < 2u * N; i++)
		if (buf[i] != (int16_t)GUARD) break;
	CHECK(i == 2u * N, "fm_opl_render wrote past out_ch * n: sample %u of %u",
			i, 2u * N);
	printf("  out_ch %u: %u of %u samples filled, tail intact\n",
			och, och * (unsigned)N, 2u * (unsigned)N);
}

#if FM_OPL3
/* ---- OPL3: waveforms, 4-op routing, panning, pair pitch ----
 *
 * These exercise what no capture we have does: waves 6 and 7, the four 4-op
 * algorithms, the panning weights, and a pair's shared pitch. The Dune AGD
 * capture touches wave 7 three times and never uses OPL3 rhythm or two of the
 * six 4-op pairs, so shape tests here are worth more than more game music.
 */

/* op1..op4 of the pair whose first channel is c, as full 9-bit addresses */
static void pair_offs(unsigned c, unsigned off[4])
{
	unsigned b0 = fm_opl_chan_bank(c), b1 = fm_opl_chan_bank(c + 3u);

	off[0] = b0 + fm_opl_slot_off(c, 0);
	off[1] = b0 + fm_opl_slot_off(c, 1);
	off[2] = b1 + fm_opl_slot_off(c + 3u, 0);
	off[3] = b1 + fm_opl_slot_off(c + 3u, 1);
}

/* a channel's own register index (0xA0/0xB0/0xC0 are added to this) */
static unsigned chan_ix(unsigned c)
{
	return fm_opl_chan_bank(c) + c % FM_OPL_CHANNELS_BANK;
}

/* op1..op4 of the ch0 + ch3 pair, as register offsets */
static const unsigned s_4op_off[4] = { 0x00, 0x03, 0x08, 0x0B };

/* One 2-op ADDITIVE voice on channel c: the modulator is held at the quietest
 * TL, so what reaches the mix is the carrier's own waveform, unmodulated. */
static void opl3_voice(fm_opl_t *o, unsigned c, unsigned wave, unsigned pan)
{
	unsigned bank = fm_opl_chan_bank(c), r = bank + c % FM_OPL_CHANNELS_BANK;
	unsigned m = bank + fm_opl_slot_off(c, 0), cc = bank + fm_opl_slot_off(c, 1);

	fm_opl_write(o, 0x20 + m, 0x21);	/* EGT hold, MULT 1 */
	fm_opl_write(o, 0x20 + cc, 0x21);
	fm_opl_write(o, 0x40 + m, 0x3F);	/* modulator: quietest TL */
	fm_opl_write(o, 0x40 + cc, 0x00);
	fm_opl_write(o, 0x60 + m, 0xF0);	/* AR 15, DR 0 */
	fm_opl_write(o, 0x60 + cc, 0xF0);
	fm_opl_write(o, 0x80 + m, 0x0F);	/* SL 0, RR 15 */
	fm_opl_write(o, 0x80 + cc, 0x0F);
	fm_opl_write(o, 0xE0 + m, 0x00);
	fm_opl_write(o, 0xE0 + cc, (uint8_t)wave);
	fm_opl_write(o, 0xC0 + r, (uint8_t)((pan << 4) | 0x01u));	/* additive, FB 0 */
	fm_opl_write(o, 0xA0 + r, 0x44);
	fm_opl_write(o, 0xB0 + r, 0x20u | (4u << 2) | 0x01u);		/* fnum 0x144, block 4 */
}

/* shape of a steady waveform: how much sits near zero, near full, and whether
 * it ever goes negative (which is the sign mask doing its job) */
static void wave_shape(const int16_t *x, unsigned n, double *zfrac, int *neg, double *full)
{
	int p = peak_of(x, n);
	unsigned z = 0, f = 0;

	*neg = 0;
	for (unsigned i = 0; i < n; i++) {
		if (abs(x[i]) <= p / 32) z++;
		if (abs(x[i]) >= p * 7 / 8) f++;
		if (x[i] < -p / 8) *neg = 1;
	}
	*zfrac = (double)z / n;
	*full = (double)f / n;
}

static void test_opl3_waves(void)
{
	/* 0 sine, 1 half, 2 abs, 3 quarter, then OPL3's own: 4 and 5 are 0 and 2
	 * at double speed and silent through the second half, 6 is a square and
	 * 7 an exponential sawtooth. */
	static const struct { const char *name; double zlo, zhi; int neg; double flo, fhi; } w[8] = {
		/* a sine sits above 7/8 of peak for 2*(119-61)/360 = 0.32 of the time */
		{ "sine",     0.00, 0.15, 1, 0.20, 0.40 },
		{ "half",     0.42, 0.68, 0, 0.00, 0.30 },
		{ "abs",      0.00, 0.15, 0, 0.00, 0.40 },
		{ "quarter",  0.42, 0.75, 0, 0.00, 0.30 },
		{ "dbl sine", 0.42, 0.68, 1, 0.00, 0.30 },
		{ "dbl abs",  0.42, 0.68, 0, 0.00, 0.30 },
		{ "square",   0.00, 0.10, 1, 0.80, 1.01 },
		{ "saw",      0.20, 0.85, 1, 0.00, 0.30 },
	};
	static int16_t buf[FS / 10];
	const unsigned n = sizeof buf / sizeof buf[0], skip = 400;
	double z5on, z5off;

	for (unsigned k = 0; k < 8; k++) {
		double zf, fl;
		int neg;

		fm_opl_init(&g_o, FS_Q8);
		fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
		opl3_voice(&g_o, 0, k, 3);
		render_opl(&g_o, buf, n);
		wave_shape(buf + skip, n - skip, &zf, &neg, &fl);
		printf("  wave %u %-9s near-zero %.2f, goes negative %d, near-full %.2f\n",
				k, w[k].name, zf, neg, fl);
		CHECK(zf >= w[k].zlo && zf <= w[k].zhi, "wave %u (%s) near-zero %.3f",
				k, w[k].name, zf);
		CHECK(neg == w[k].neg, "wave %u (%s) negative %d, want %d",
				k, w[k].name, neg, w[k].neg);
		CHECK(fl >= w[k].flo && fl <= w[k].fhi, "wave %u (%s) near-full %.3f",
				k, w[k].name, fl);
	}

	/* the select is 3 bits only while NEW is set; without it, and with WSE on,
	 * wave 5 must fold onto wave 1 */
	fm_opl_init(&g_o, FS_Q8);
	fm_opl_write(&g_o, 0x01, 0x20);		/* WSE */
	opl3_voice(&g_o, 0, 5, 3);
	render_opl(&g_o, buf, n);
	{
		int neg;
		double fl;
		wave_shape(buf + skip, n - skip, &z5off, &neg, &fl);
		CHECK(neg == 0, "folded wave 5 should not go negative");
	}
	fm_opl_init(&g_o, FS_Q8);
	fm_opl_write(&g_o, 0x01, 0x20);
	opl3_voice(&g_o, 0, 1, 3);
	render_opl(&g_o, buf, n);
	{
		int neg;
		double fl;
		wave_shape(buf + skip, n - skip, &z5on, &neg, &fl);
	}
	printf("  NEW off: wave 5 folds to wave 1 (near-zero %.2f vs %.2f)\n", z5off, z5on);
	CHECK(fabs(z5off - z5on) < 0.03, "wave 5 did not fold onto 1 without NEW");
}

/* the ch0 + ch3 pair, all four operators at full, keyed from ch0 */
static void opl3_4op_setup(fm_opl_t *o, unsigned alg)
{
	fm_opl_init(o, FS_Q8);
	fm_opl_write(o, FM_OPL_R_NEW, 0x01);
	fm_opl_write(o, FM_OPL_R_4OP, 0x01);		/* weld ch0 to ch3 */
	for (unsigned j = 0; j < 4; j++) {
		fm_opl_write(o, 0x20 + s_4op_off[j], 0x21);
		fm_opl_write(o, 0x40 + s_4op_off[j], 0x00);
		fm_opl_write(o, 0x60 + s_4op_off[j], 0xF0);
		fm_opl_write(o, 0x80 + s_4op_off[j], 0x0F);
		fm_opl_write(o, 0xE0 + s_4op_off[j], 0x00);
	}
	fm_opl_write(o, 0xC0, (uint8_t)(0x30u | ((alg >> 1) & 1u)));	/* pan both + CNT of ch0 */
	fm_opl_write(o, 0xC3, (uint8_t)(0x30u | (alg & 1u)));		/* CNT of the partner */
	fm_opl_write(o, 0xA0, 0x44);
	fm_opl_write(o, 0xB0, 0x20u | (4u << 2) | 0x01u);		/* keys all four */
}

static void test_opl3_4op(void)
{
	/* which of op1..op4 reach the output, per algorithm (bit 0 = op1) */
	static const unsigned heard[4] = { 0x8u, 0xAu, 0x9u, 0xDu };
	static int16_t buf[FS / 20];
	const unsigned n = sizeof buf / sizeof buf[0];

	for (unsigned alg = 0; alg < 4; alg++) {
		int ref, no_out, no_mod;

		opl3_4op_setup(&g_o, alg);
		render_opl(&g_o, buf, n);
		ref = peak_of(buf, n);

		/* muting every operator the algorithm sends to the output must
		 * silence the voice */
		opl3_4op_setup(&g_o, alg);
		for (unsigned j = 0; j < 4; j++)
			if ((heard[alg] >> j) & 1u)
				fm_opl_write(&g_o, 0x40 + s_4op_off[j], 0x3F);
		render_opl(&g_o, buf, n);
		no_out = peak_of(buf, n);

		/* muting only the operators that modulate must NOT silence it */
		opl3_4op_setup(&g_o, alg);
		for (unsigned j = 0; j < 4; j++)
			if (!((heard[alg] >> j) & 1u))
				fm_opl_write(&g_o, 0x40 + s_4op_off[j], 0x3F);
		render_opl(&g_o, buf, n);
		no_mod = peak_of(buf, n);

		printf("  alg %u (CNT %u/%u): peak %5d, outputs muted %4d, modulators muted %5d\n",
				alg, (alg >> 1) & 1u, alg & 1u, ref, no_out, no_mod);
		CHECK(ref > 1000, "4-op alg %u is silent (peak %d)", alg, ref);
		CHECK(no_out * 10 < ref, "alg %u: muting its outputs left %d of %d",
				alg, no_out, ref);
		CHECK(no_mod * 10 > ref * 3, "alg %u: muting its modulators left only %d of %d",
				alg, no_mod, ref);
	}
}

static void test_opl3_pan(void)
{
	static int16_t buf[FS / 20];
	const unsigned n = sizeof buf / sizeof buf[0];
	int p[4], q1, q3;

	for (unsigned pan = 0; pan < 4; pan++) {
		fm_opl_init(&g_o, FS_Q8);
		fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
		opl3_voice(&g_o, 0, 0, pan);
		render_opl(&g_o, buf, n);
		p[pan] = peak_of(buf, n);
	}
	printf("  pan: neither %d, left %d, right %d, both %d\n", p[0], p[1], p[2], p[3]);
	CHECK(p[3] > 1000, "pan both: silent (peak %d)", p[3]);
	CHECK(p[0] * 50 < p[3], "a channel routed to neither side must be silent: %d of %d",
			p[0], p[3]);
	CHECK(p[1] == p[2], "left-only %d and right-only %d must weigh the same", p[1], p[2]);
	CHECK(p[1] * 2 > p[3] * 9 / 10 && p[1] * 2 < p[3] * 11 / 10,
			"one-sided should be half of both: %d vs %d", p[1], p[3]);

	/* with NEW off the panning bits do not exist, so they change nothing */
	fm_opl_init(&g_o, FS_Q8);
	opl3_voice(&g_o, 0, 0, 1);
	render_opl(&g_o, buf, n);
	q1 = peak_of(buf, n);
	fm_opl_init(&g_o, FS_Q8);
	opl3_voice(&g_o, 0, 0, 3);
	render_opl(&g_o, buf, n);
	q3 = peak_of(buf, n);
	printf("  NEW off: one-sided %d, both %d (must match)\n", q1, q3);
	CHECK(q1 == q3, "with NEW off panning must be ignored (%d vs %d)", q1, q3);
}

/* All six 4-op pairs: bits 0-2 are ch0+3, ch1+4, ch2+5 in the first bank, bits
 * 3-5 the same three in the second. The Dune capture only ever sets bits 0-3,
 * so bits 4 and 5 (ch10+13, ch11+14) are untested by any file we have. */
static void test_opl3_4op_pairs(void)
{
	static const unsigned first[6] = { 0u, 1u, 2u, 9u, 10u, 11u };
	static int16_t buf[FS / 20];
	const unsigned n = sizeof buf / sizeof buf[0];

	for (unsigned b = 0; b < 6; b++) {
		unsigned c = first[b], off[4];
		int ref, muted;

		pair_offs(c, off);
		for (unsigned pass = 0; pass < 2; pass++) {
			fm_opl_init(&g_o, FS_Q8);
			fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
			fm_opl_write(&g_o, FM_OPL_R_4OP, (uint8_t)(1u << b));
			for (unsigned j = 0; j < 4; j++) {
				/* 0x20 + off: without the 0x20 this writes 0x104
				 * for the ch10 pair, i.e. the 4-op mask itself */
				fm_opl_write(&g_o, 0x20 + off[j], 0x21);
				fm_opl_write(&g_o, 0x40 + off[j], 0x00);
				fm_opl_write(&g_o, 0x60 + off[j], 0xF0);
				fm_opl_write(&g_o, 0x80 + off[j], 0x0F);
				fm_opl_write(&g_o, 0xE0 + off[j], 0x00);
			}
			/* alg 0: 1 -> 2 -> 3 -> 4, so only op4 is heard */
			fm_opl_write(&g_o, 0xC0 + chan_ix(c), 0x30);
			fm_opl_write(&g_o, 0xC0 + chan_ix(c + 3u), 0x30);
			if (pass)
				fm_opl_write(&g_o, 0x40 + off[3], 0x3F);	/* mute op4 */
			fm_opl_write(&g_o, 0xA0 + chan_ix(c), 0x44);
			fm_opl_write(&g_o, 0xB0 + chan_ix(c), 0x20u | (4u << 2) | 0x01u);
			render_opl(&g_o, buf, n);
			if (pass)
				muted = peak_of(buf, n);
			else
				ref = peak_of(buf, n);
		}
		printf("  0x104 bit %u (ch%u + ch%u): peak %5d, op4 muted %4d\n",
				b, c, c + 3u, ref, muted);
		CHECK(ref > 1000, "4-op pair on bit %u (ch%u+ch%u) is silent", b, c, c + 3u);
		CHECK(muted * 10 < ref, "pair on bit %u: muting op4 left %d of %d",
				b, muted, ref);
	}
}

/* 0x20 + off is what the loop above writes first; keep the intent readable */
static void test_opl3_rhythm(void)
{
	static int16_t buf[FS / 10];
	const unsigned n = sizeof buf / sizeof buf[0];
	int quiet, hit, panned, bank1, bd_hi;

	/* rhythm mode with NEW set: the drum section is in the first bank only */
	fm_opl_init(&g_o, FS_Q8);
	fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON);
	{
		unsigned hh = fm_opl_slot_off(7, 0);
		fm_opl_write(&g_o, 0x20 + hh, 0x01);		/* MULT 1, no EGT */
		fm_opl_write(&g_o, 0x40 + hh, 0x00);
		fm_opl_write(&g_o, 0x60 + hh, 0xF8);		/* AR 15, DR 8 */
		fm_opl_write(&g_o, 0x80 + hh, 0x0F);		/* SL 0, RR 15 */
		fm_opl_write(&g_o, 0xC7, 0x30);			/* channel 7: both sides */
		fm_opl_write(&g_o, 0xA7, 0x20);
		fm_opl_write(&g_o, 0xB7, 0x05);
	}
	render_opl(&g_o, buf, n);
	quiet = peak_of(buf, n);
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON | FM_RHY_HH);	/* hit the hi-hat */
	render_opl(&g_o, buf, n);
	hit = peak_of(buf, n);

	/* the same hit with channel 7 routed to one side only: half the level,
	 * which also proves the drum section is not skipping pan_atten() */
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON);
	fm_opl_write(&g_o, 0xC7, 0x10);			/* left only */
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON | FM_RHY_HH);
	render_opl(&g_o, buf, n);
	panned = peak_of(buf, n);

	printf("  rhythm with NEW: idle %d, hi-hat %d, hi-hat panned one side %d\n",
			quiet, hit, panned);
	CHECK(quiet * 20 < hit, "rhythm: nothing before the hit? idle %d vs hit %d", quiet, hit);
	CHECK(hit > 1000, "rhythm hi-hat silent with NEW set (peak %d)", hit);
	CHECK(panned * 2 > hit * 8 / 10 && panned * 2 < hit * 12 / 10,
			"a one-sided drum should be half as loud: %d vs %d", panned, hit);

	/* rhythm must not disturb the second bank: a melodic voice on ch9 still
	 * sounds while the drum section is on */
	fm_opl_init(&g_o, FS_Q8);
	fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON);
	opl3_voice(&g_o, 9, 0, 3);
	render_opl(&g_o, buf, n);
	bank1 = peak_of(buf, n);
	CHECK(bank1 > 1000, "second-bank channel went silent in rhythm mode (peak %d)", bank1);

	/* there is one drum section, in the first bank: 0x1BD is not a second one */
	fm_opl_init(&g_o, FS_Q8);
	fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
	fm_opl_write(&g_o, FM_OPL_BANK1 + 0xBD, FM_RHY_ON | FM_RHY_BD | FM_RHY_HH);
	render_opl(&g_o, buf, n);
	bd_hi = peak_of(buf, n);
	printf("  second bank 0x1BD ignored: peak %d; ch9 melodic under rhythm: %d\n",
			bd_hi, bank1);
	CHECK(bd_hi == 0, "0x1BD must not start a second drum section (peak %d)", bd_hi);
	CHECK(!fm_opl_reg(&g_o, 0xBD), "0x1BD must not alias the first bank's 0xBD");
}

static void test_opl3_pair_pitch(void)
{
	static int16_t buf[FS];
	double want = 324.0 * 49716.0 / 65536.0;	/* fnum 0x144, block 4 */
	double paired, broken;

	/* alg 0 sends only op4 to the output; mute op1..op3 so it is a clean sine.
	 * The partner asks for twice the pitch and must be ignored while welded. */
	opl3_4op_setup(&g_o, 0);
	fm_opl_write(&g_o, 0xA3, 0x44);
	fm_opl_write(&g_o, 0xB3, 0x20u | (5u << 2) | 0x01u);
	for (unsigned j = 0; j < 3; j++)
		fm_opl_write(&g_o, 0x40 + s_4op_off[j], 0x3F);
	render_opl(&g_o, buf, FS);
	paired = pitch(buf + FS / 4, FS / 2);

	/* break the pair: the partner's own pitch registers come back */
	fm_opl_write(&g_o, FM_OPL_R_4OP, 0x00);
	fm_opl_write(&g_o, 0x48, 0x3F);			/* its modulator quiet */
	fm_opl_write(&g_o, 0x4B, 0x00);			/* its carrier at full */
	fm_opl_write(&g_o, 0xC3, 0x30);			/* pan both, FM */
	fm_opl_write(&g_o, 0xB3, 0x20u | (5u << 2) | 0x01u);
	render_opl(&g_o, buf, FS);
	broken = pitch(buf + FS / 4, FS / 2);

	printf("  paired: %.1f Hz (want %.1f, partner asked %.1f); unpaired: %.1f Hz\n",
			paired, want, want * 2.0, broken);
	CHECK(fabs(paired - want) < 3.0, "a pair must run at its FIRST channel's pitch: %.1f", paired);
	CHECK(fabs(broken - want * 2.0) < 6.0,
			"breaking a pair must restore the partner's own pitch: %.1f", broken);
}

/* ---- stereo output (fm_opl_stereo) ---- */

/* peak of one side of an interleaved stereo buffer of n frames */
static int peak_side(const int16_t *x, unsigned n, unsigned side)
{
	int p = 0;
	for (unsigned i = 0; i < n; i++)
		if (abs(x[2 * i + side]) > p) p = abs(x[2 * i + side]);
	return p;
}

static void render_opl_st(fm_opl_t *o, int16_t *buf, unsigned n)
{
	for (unsigned i = 0; i < n; i += FM_BLOCK_MAX)
		fm_opl_render(o, buf + 2 * i, n - i < FM_BLOCK_MAX ? n - i : FM_BLOCK_MAX);
}

static fm_opl_t g_o2;

static void test_opl3_stereo(void)
{
	enum { N = FS / 20 };
	static int16_t mono[N], st[2 * N];
	int pl, pr, same;

	/* 1. OPL2 material and centred OPL3 voices: L = R = the mono output, to
	 * the sample (so the stereo path costs OPL2 songs nothing in fidelity) */
	for (unsigned opl3 = 0; opl3 < 2; opl3++) {
		fm_opl_init(&g_o, FS_Q8);
		fm_opl_init(&g_o2, FS_Q8);
		fm_opl_stereo(&g_o2, true);
		CHECK(fm_opl_out_ch(&g_o) == 1 && fm_opl_out_ch(&g_o2) == 2, "out_ch");
		if (opl3) {
			fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
			fm_opl_write(&g_o2, FM_OPL_R_NEW, 0x01);
			opl3_voice(&g_o, 9, 0, 3);
			opl3_voice(&g_o2, 9, 0, 3);
		} else {
			opl_sine(&g_o, 0x244, 4, 0x00);
			opl_sine(&g_o2, 0x244, 4, 0x00);
		}
		render_opl(&g_o, mono, N);
		render_opl_st(&g_o2, st, N);
		same = 1;
		for (unsigned i = 0; i < N; i++)
			if (st[2 * i] != mono[i] || st[2 * i + 1] != mono[i])
				same = 0;
		CHECK(peak_of(mono, N) > 1000, "stereo test voice silent");
		CHECK(same, "%s: stereo L/R must equal the mono output exactly",
				opl3 ? "OPL3 centred" : "OPL2");
	}

	/* 2. one side only: heard there at FULL level, the other side silent,
	 * and the mono fold is half of it (L + R) / 2 */
	for (unsigned pan = 1; pan <= 2; pan++) {
		int pc, pm;

		fm_opl_init(&g_o, FS_Q8);
		fm_opl_stereo(&g_o, true);
		fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
		opl3_voice(&g_o, 0, 0, 3);
		render_opl_st(&g_o, st, N);
		pc = peak_side(st, N, 0);		/* centred, for reference */

		fm_opl_init(&g_o, FS_Q8);
		fm_opl_stereo(&g_o, true);
		fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
		opl3_voice(&g_o, 0, 0, pan);
		render_opl_st(&g_o, st, N);
		pl = peak_side(st, N, 0);
		pr = peak_side(st, N, 1);

		fm_opl_init(&g_o, FS_Q8);
		fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
		opl3_voice(&g_o, 0, 0, pan);
		render_opl(&g_o, mono, N);
		pm = peak_of(mono, N);

		printf("  stereo %s only: L %d, R %d (centred %d), mono fold %d\n",
				pan == 1 ? "left" : "right", pl, pr, pc, pm);
		CHECK((pan == 1 ? pr : pl) == 0, "the other side must be silent: %d",
				pan == 1 ? pr : pl);
		CHECK((pan == 1 ? pl : pr) == pc, "the panned side must be at full level: %d vs %d",
				pan == 1 ? pl : pr, pc);
		CHECK(abs(pm * 2 - pc) <= 2, "mono fold should be half: %d vs %d", pm, pc);
	}

	/* 3. the side accumulators are cleared after use: panned, then a SHORTER
	 * block still panned, then the same voice centred -- with stale samples
	 * left past the short block, the centred block would come out L != R */
	fm_opl_init(&g_o, FS_Q8);
	fm_opl_stereo(&g_o, true);
	fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
	opl3_voice(&g_o, 0, 0, 1);
	fm_opl_render(&g_o, st, FM_BLOCK_MAX);
	fm_opl_render(&g_o, st, FM_BLOCK_MAX / 2);
	fm_opl_write(&g_o, 0xC0, 0x31);			/* both sides now */
	fm_opl_render(&g_o, st, FM_BLOCK_MAX);
	same = 1;
	for (unsigned i = 0; i < FM_BLOCK_MAX; i++)
		if (st[2 * i] != st[2 * i + 1])
			same = 0;
	CHECK(peak_side(st, FM_BLOCK_MAX, 0) > 1000, "re-centred voice silent");
	CHECK(same, "stale side samples after a shorter block (L != R once centred)");

	/* 4. rhythm drums take their own channel's side: hi-hat (ch 7) left,
	 * top cymbal (ch 8) right */
	fm_opl_init(&g_o, FS_Q8);
	fm_opl_stereo(&g_o, true);
	fm_opl_write(&g_o, FM_OPL_R_NEW, 0x01);
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON);
	for (unsigned k = 0; k < 2; k++) {
		unsigned s = k ? fm_opl_slot_off(8, 1) : fm_opl_slot_off(7, 0);
		fm_opl_write(&g_o, 0x20 + s, 0x01);
		fm_opl_write(&g_o, 0x40 + s, 0x00);
		fm_opl_write(&g_o, 0x60 + s, 0xF8);
		fm_opl_write(&g_o, 0x80 + s, 0x0F);
	}
	fm_opl_write(&g_o, 0xC7, 0x10);			/* channel 7: left */
	fm_opl_write(&g_o, 0xC8, 0x20);			/* channel 8: right */
	fm_opl_write(&g_o, 0xA7, 0x20);
	fm_opl_write(&g_o, 0xB7, 0x05);
	fm_opl_write(&g_o, 0xA8, 0x20);
	fm_opl_write(&g_o, 0xB8, 0x05);
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON | FM_RHY_HH);
	render_opl_st(&g_o, st, N);
	pl = peak_side(st, N, 0);
	pr = peak_side(st, N, 1);
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON);
	render_opl_st(&g_o, st, N);			/* let the hi-hat go */
	fm_opl_write(&g_o, 0xBD, FM_RHY_ON | FM_RHY_TC);
	render_opl_st(&g_o, st, N);
	printf("  rhythm stereo: hi-hat L %d R %d; cymbal L %d R %d\n", pl, pr,
			peak_side(st, N, 0), peak_side(st, N, 1));
	CHECK(pl > 1000 && pr == 0, "hi-hat (ch 7, left) leaked right: L %d R %d", pl, pr);
	CHECK(peak_side(st, N, 1) > 1000, "cymbal (ch 8, right) silent on the right");

	/* 5. the event player steps its output by frames: a DRO-style register
	 * write mid-block through fm_evplay must keep L/R interleaving intact */
	{
		/* v2.0, OPL3; the key-on comes 10 ms in, so fm_evplay splits the
		 * 1000-frame call there and must step the output by 2 per frame */
		static const uint8_t dro[] = {
			'D', 'B', 'R', 'A', 'W', 'O', 'P', 'L', 2, 0, 0, 0,
			9, 0, 0, 0, 10, 0, 0, 0,		/* 9 pairs, 10 ms */
			2, 0, 0, 0xFE, 0xFF, 8,			/* OPL3; delays 0xFE/0xFF; 8 codes */
			0x05, 0x23, 0x43, 0x63, 0xC0, 0xB0, 0xA0, 0x83,
			0x80 | 0, 0x01,				/* 0x105: NEW */
			1, 0x21, 2, 0x00, 3, 0xF0, 7, 0x0F,	/* ch0 carrier: EGT, TL 0, AR 15 */
			4, 0x11,				/* 0xC0: left only, additive */
			6, 0x44,				/* 0xA0 */
			0xFE, 9,				/* 10 ms */
			5, 0x31,				/* 0xB0: key on, block 4 */
		};
		fm_dro_t d;
		int16_t big[2 * 1000];

		fm_opl_init(&g_o, FS_Q8);
		fm_opl_stereo(&g_o, true);
		CHECK(fm_dro_open(&d, dro, sizeof dro, FS_Q8) == FM_DRO_OK, "stereo DRO open");
		fm_dro_render(&d, &g_o, big, 1000);
		pl = peak_side(big, 1000, 0);
		pr = peak_side(big, 1000, 1);
		printf("  DRO through fm_evplay, stereo: L %d R %d\n", pl, pr);
		CHECK(pl > 1000 && pr == 0, "evplay stereo stride: L %d R %d", pl, pr);
	}
}

/* the output stage ('synth stereo'): normal leaves the block alone, swap
 * trades the sides, mono packs (L + R) / 2 into the front half, in place */
static void test_out_stage(void)
{
	enum { N = 5 };
	static const int16_t src[2 * N] = { 100, -100, 32767, 32767, -32768, -32768, 3, 0, -3, 0 };
	static const int16_t mono[N] = { 0, 32767, -32768, 1, -2 };	/* >> 1 floors */
	int16_t b[2 * N];

	memcpy(b, src, sizeof b);
	CHECK(fm_out_stage(b, N, FM_OUT_NORMAL) && !memcmp(b, src, sizeof b), "normal must not touch");
	CHECK(fm_out_stage(b, N, FM_OUT_SWAP), "swap stays stereo");
	for (unsigned i = 0; i < N; i++)
		CHECK(b[2 * i] == src[2 * i + 1] && b[2 * i + 1] == src[2 * i], "swap frame %u", i);
	memcpy(b, src, sizeof b);
	CHECK(!fm_out_stage(b, N, FM_OUT_MONO), "mono reports mono");
	for (unsigned i = 0; i < N; i++)
		CHECK(b[i] == mono[i], "mono frame %u: %d, want %d", i, b[i], mono[i]);
}
#endif /* FM_OPL3 */

/* ---- which bank a song asks for ----
 *
 * The one rule a player and the host renderer (tools/render/mid_render.c)
 * share, so this table is the specification rather than a description.
 */
static void test_bank_path(void)
{
	static const struct { const char *song, *side, *dflt; } t[] = {
		/* a .mid gives its extension up, whatever its case */
		{ "Song.mid",       "Song.fmb",          "default.fmb" },
		{ "Song.MID",       "Song.fmb",          "default.fmb" },
		{ "Song.Mid",       "Song.fmb",          "default.fmb" },
		/* any other name keeps all of itself and just gains the suffix */
		{ "Song.midi",      "Song.midi.fmb",     "default.fmb" },
		{ "Song.rmi",       "Song.rmi.fmb",      "default.fmb" },
		{ "Song",           "Song.fmb",          "default.fmb" },
		{ ".mid",           ".mid.fmb",          "default.fmb" },
		/* the directory comes along, and only the name is read */
		{ "dune2/Song.mid", "dune2/Song.fmb",    "dune2/default.fmb" },
		{ "/a/b/Song.mid",  "/a/b/Song.fmb",     "/a/b/default.fmb" },
		{ "a\\b\\Song.mid", "a\\b\\Song.fmb",    "a\\b\\default.fmb" },
		{ "a.mid/Song",     "a.mid/Song.fmb",    "a.mid/default.fmb" },
		{ "x/",             "x/.fmb",            "x/default.fmb" },
	};
	char buf[64];
	unsigned i, n;

	for (i = 0; i < sizeof t / sizeof t[0]; i++) {
		n = fm_bank_song_path(t[i].song, FM_BANK_WANT_SIDECAR, buf, sizeof buf);
		CHECK(n == strlen(t[i].side) && !strcmp(buf, t[i].side), "%s -> sidecar %s (%u), want %s",
				t[i].song, buf, n, t[i].side);
		n = fm_bank_song_path(t[i].song, FM_BANK_WANT_DEFAULT, buf, sizeof buf);
		CHECK(n == strlen(t[i].dflt) && !strcmp(buf, t[i].dflt), "%s -> default %s (%u), want %s",
				t[i].song, buf, n, t[i].dflt);
	}
	/* no room: the length it wanted, and not one byte written ("Song.fmb" is 8,
	 * so 8 is the name without its NUL and 9 is exactly enough) */
	memset(buf, '@', sizeof buf);
	CHECK(fm_bank_song_path("Song.mid", FM_BANK_WANT_SIDECAR, buf, 8) == 8 && buf[0] == '@',
			"room for the name but not its NUL: nothing written");
	CHECK(fm_bank_song_path("dune2/Song.mid", FM_BANK_WANT_DEFAULT, buf, 17) == 17 && buf[0] == '@',
			"default, one byte short: nothing written");
	CHECK(fm_bank_song_path("Song.mid", FM_BANK_WANT_SIDECAR, buf, 9) == 8
			&& !strcmp(buf, "Song.fmb"), "one more byte is enough");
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
	printf("test_out_ch_contract\n"); test_out_ch_contract();
#if FM_OPL3
	printf("test_opl3_waves\n");      test_opl3_waves();
	printf("test_opl3_4op\n");        test_opl3_4op();
	printf("test_opl3_4op_pairs\n");  test_opl3_4op_pairs();
	printf("test_opl3_rhythm\n");     test_opl3_rhythm();
	printf("test_opl3_pan\n");        test_opl3_pan();
	printf("test_opl3_pair_pitch\n"); test_opl3_pair_pitch();
	printf("test_opl3_stereo\n");     test_opl3_stereo();
	printf("test_out_stage\n");       test_out_stage();
#endif
	printf("test_pitch_q8\n");    test_pitch_q8();
	printf("test_bend\n");        test_bend();
	printf("test_volume\n");      test_volume();
	printf("test_sustain\n");     test_sustain();
	printf("test_vibrato\n");     test_vibrato();
	printf("test_program\n");     test_program();
	printf("test_gm_drums\n");    test_gm_drums();
	printf("test_midi_parser\n"); test_midi_parser();
	printf("test_smf_timing\n");  test_smf_timing();
	printf("test_smf_misc\n");    test_smf_misc();
	printf("test_smf_seek\n");    test_smf_seek();
	printf("test_smf_stream\n");  test_smf_stream();
	printf("test_bank\n");        test_bank();
	printf("test_bank_v2\n");     test_bank_v2();
	printf("test_bank_path\n");   test_bank_path();
#if FM_OPL3
	/* test_bank_stream lives in the OPL3 block above, so its call belongs
	 * here: calling it unguarded is what broke the OPL2-only build */
	printf("test_bank_stream\n"); test_bank_stream();
	printf("test_bank_full_4op\n"); test_bank_full_4op();
	printf("test_opl3_synth\n");  test_opl3_synth();
#if FM_SYNTH_CHIPS > 1
	printf("test_multichip\n");  test_multichip();
#endif
#endif
	printf(g_fail ? "FAILED\n" : "ALL PASSED\n");
	return g_fail;
}
