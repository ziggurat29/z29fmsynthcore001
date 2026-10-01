/* Polyphonic 2-operator FM synth -- see fm_synth.h */
#include <string.h>
#include "fm_op.h"
#include "fm_synth.h"

#define OPL_CLOCK_HZ 49716u	/* OPL2 sample clock: only used to derive block/F-number */

/* A4 = 440: Q8 Hz of notes 120..131; lower octaves shift right */
static const uint32_t s_note_top[12] = {
	2143237u, 2270680u, 2405702u, 2548752u, 2700309u, 2860878u,
	3030994u, 3211227u, 3402176u, 3604480u, 3818814u, 4045892u,
};

/* MULT register -> multiple * 2 */
static const uint8_t s_mul2[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };

/* KSL at block 7 by F-number top 4 bits, 1/8 dB (6 dB/oct setting halves per octave step) */
static const uint8_t s_ksl_rom[16] = { 0, 72, 96, 111, 120, 129, 135, 141, 144, 150, 153, 156, 159, 162, 165, 168 };

uint32_t fm_note_freq_q8(unsigned note)
{
	if (note > 127u)
		note = 127u;
	return s_note_top[note % 12u] >> (10u - note / 12u);
}

void fm_synth_init(fm_synth_t *s, uint32_t fs_q8)
{
	memset(s, 0, sizeof(*s));
	s->fs_q8 = fs_q8;
	s->am_inc = fm_phase_inc(947u, fs_q8);		/* 3.7 Hz */
	s->vib_inc = fm_phase_inc(1554u, fs_q8);	/* 6.07 Hz */
	for (unsigned i = 0; i < FM_VOICES; i++)
		for (unsigned k = 0; k < 2; k++)
			s->v[i].op[k].env.level = FM_EG_MAX << 16;
}

void fm_synth_program(fm_synth_t *s, unsigned chan, const fm_patch_t *p)
{
	if (chan < FM_CHANNELS)
		s->prog[chan] = p;
}

/* OPL block and F-number that would play freq (for KSL / KSR only) */
static void opl_block_fnum(uint32_t freq_q8, unsigned *block, unsigned *fnum)
{
	unsigned b = 0;
	uint32_t f;

	for (;;) {
		/* fnum = f * 2^(20 - b) / 49716 */
		f = (uint32_t)(((uint64_t)freq_q8 << (20u - b)) / (OPL_CLOCK_HZ * 256u));
		if (f < 1024u || b == 7u)
			break;
		b++;
	}
	*block = b;
	*fnum = f > 1023u ? 1023u : f;
}

static void slot_setup(fm_synth_t *s, fm_slot_t *o, const uint8_t *r, unsigned k,
		uint32_t base_inc, unsigned block, unsigned fnum)
{
	uint8_t chr = r[FM_P_MCHAR + k], ksltl = r[FM_P_MKSLTL + k];
	uint8_t ardr = r[FM_P_MARDR + k], slrr = r[FM_P_MSLRR + k];
	unsigned keycode = block * 2u + ((fnum >> 9) & 1u);
	unsigned ksr = (chr & 0x10u) ? keycode : keycode >> 2;
	unsigned ksl = ksltl >> 6, atten = (ksltl & 0x3Fu) * 4u;	/* TL 0.75 dB */

	if (ksl) {
		int kv = (int)s_ksl_rom[fnum >> 6] - 24 * (7 - (int)block);
		if (kv > 0) {
			unsigned a = (unsigned)kv * 4u / 3u;	/* 1/8 dB x2 -> 0.1875 dB */
			atten += ksl == 3u ? a : ksl == 1u ? a >> 1 : a >> 2;
		}
	}
	o->atten = (uint16_t)atten;
	o->inc = (uint32_t)(((uint64_t)base_inc * s_mul2[chr & 15u]) >> 1);
	/* OPL2 waves as masks on the 10-bit phase (see fm_wave_atten):
	 * 0 sine, 1 half (zero 2nd half), 2 abs (no sign), 3 quarter (zero odd quarters, no mirror) */
	switch (r[FM_P_MWAVE + k] & 3u) {
	case 1:  o->zmask = 0x200u; o->mmask = 0x100u; o->smask = 0;      break;
	case 2:  o->zmask = 0;      o->mmask = 0x100u; o->smask = 0;      break;
	case 3:  o->zmask = 0x100u; o->mmask = 0;      o->smask = 0;      break;
	default: o->zmask = 0;      o->mmask = 0x100u; o->smask = 0x200u; break;
	}
	o->am = (chr >> 7) & 1u;
	o->vib = (chr >> 6) & 1u;
	fm_env_setup(&o->env, s->fs_q8, fm_env_rate(ardr >> 4, ksr), fm_env_rate(ardr & 15u, ksr),
			fm_env_rate(slrr & 15u, ksr), slrr >> 4, (chr & 0x20u) != 0);
}

static fm_voice_t *pick_voice(fm_synth_t *s, unsigned chan, unsigned note)
{
	fm_voice_t *best = NULL;
	unsigned i;

	/* same note still sounding on this channel: retrigger it */
	for (i = 0; i < FM_VOICES; i++)
		if (s->v[i].active && s->v[i].chan == chan && s->v[i].note == note)
			return &s->v[i];
	for (i = 0; i < FM_VOICES; i++)
		if (!s->v[i].active)
			return &s->v[i];
	/* steal: oldest released voice, else oldest */
	for (i = 0; i < FM_VOICES; i++) {
		fm_voice_t *v = &s->v[i];
		if (!best || (v->keyed == best->keyed ? (int32_t)(v->age - best->age) < 0 : !v->keyed))
			best = v;
	}
	s->steals++;
	return best;
}

void fm_synth_note_on(fm_synth_t *s, unsigned chan, unsigned note, unsigned vel)
{
	const fm_patch_t *p;
	fm_voice_t *v;
	unsigned block, fnum, velatt;
	uint32_t freq, base;

	if (chan >= FM_CHANNELS || note > 127u)
		return;
	if (!vel) {
		fm_synth_note_off(s, chan, note);
		return;
	}
	if (vel > 127u)
		vel = 127u;
	p = s->prog[chan] ? s->prog[chan] : &g_fm_patches[0].p;
	v = pick_voice(s, chan, note);

	freq = fm_note_freq_q8(note);
	base = fm_phase_inc(freq, s->fs_q8);
	opl_block_fnum(freq, &block, &fnum);
	slot_setup(s, &v->op[0], p->r, 0, base, block, fnum);
	slot_setup(s, &v->op[1], p->r, 1, base, block, fnum);
	v->fb = (p->r[FM_P_FBCNT] >> 1) & 7u;
	v->cnt = p->r[FM_P_FBCNT] & 1u;

	/* velocity: 0.25 dB per step below 127 on the audible operator(s) */
	velatt = (127u - vel) * 4u / 3u;
	v->op[1].atten = (uint16_t)(v->op[1].atten + velatt);
	if (v->cnt)
		v->op[0].atten = (uint16_t)(v->op[0].atten + velatt);

	if (!v->active) {
		/* fresh voice: start phases at 0 so every note begins the same way */
		v->op[0].phase = v->op[1].phase = 0;
		v->fb1 = v->fb2 = 0;
	}
	v->chan = (uint8_t)chan;
	v->note = (uint8_t)note;
	v->age = ++s->age;
	v->keyed = true;
	v->active = true;
	fm_env_key_on(&v->op[0].env);
	fm_env_key_on(&v->op[1].env);
}

void fm_synth_note_off(fm_synth_t *s, unsigned chan, unsigned note)
{
	for (unsigned i = 0; i < FM_VOICES; i++) {
		fm_voice_t *v = &s->v[i];
		if (v->keyed && v->chan == chan && v->note == note) {
			v->keyed = false;
			fm_env_key_off(&v->op[0].env);
			fm_env_key_off(&v->op[1].env);
		}
	}
}

void fm_synth_all_off(fm_synth_t *s)
{
	for (unsigned i = 0; i < FM_VOICES; i++) {
		fm_voice_t *v = &s->v[i];
		if (v->keyed) {
			v->keyed = false;
			fm_env_key_off(&v->op[0].env);
			fm_env_key_off(&v->op[1].env);
		}
	}
}

void fm_synth_silence(fm_synth_t *s)
{
	for (unsigned i = 0; i < FM_VOICES; i++) {
		fm_voice_t *v = &s->v[i];
		v->keyed = v->active = false;
		for (unsigned k = 0; k < 2; k++) {
			v->op[k].env.stage = FM_EG_OFF;
			v->op[k].env.level = FM_EG_MAX << 16;
		}
	}
}

unsigned fm_synth_active(const fm_synth_t *s)
{
	unsigned n = 0;
	for (unsigned i = 0; i < FM_VOICES; i++)
		n += s->v[i].active;
	return n;
}

/* triangle 0..65535 from a 32-bit phase */
static uint32_t tri16(uint32_t ph)
{
	uint32_t u = ph >> 15;	/* 0..131071 */
	return u < 65536u ? u : 131071u - u;
}

#if defined(__GNUC__)
#define FM_INLINE static inline __attribute__((always_inline))
#else
#define FM_INLINE static inline
#endif

/* one operator sample: 10-bit phase, attenuation in 1/256 octave, wave masks */
FM_INLINE int32_t op_out(uint32_t p, uint32_t att, uint32_t zm, uint32_t mm, uint32_t sm)
{
	uint32_t q, a;
	int32_t mag;

	if (p & zm)
		return 0;
	q = p & 0xFFu;
	if (p & mm)
		q ^= 0xFFu;
	a = g_fm_logsin[q] + att;
	if (a >= FM_ATTEN_SILENT)
		return 0;
	mag = (int32_t)(g_fm_exp[a & 0xFFu] >> (a >> 8));
	return (p & sm) ? -mag : mag;
}

/* One operator over n samples, one pass (few live values: stays in registers).
 *   fb:  modulator self-feedback (v->fb), writes out[]
 *   pm:  carrier phase modulation input (NULL = none), adds into out[] */
FM_INLINE void op_pass(fm_voice_t *v, fm_slot_t *o, uint32_t inc, uint32_t att,
		const int32_t *pm, int32_t *out, unsigned n, const bool modulator)
{
	uint32_t ph = o->phase, zm = o->zmask, mm = o->mmask, sm = o->smask;
	unsigned sh = v->fb ? 8u - v->fb : 0u;
	bool fb = modulator && v->fb;
	int32_t f1 = v->fb1, f2 = v->fb2;

	for (unsigned i = 0; i < n;) {
		unsigned k = n - i < FM_EG_SUB ? n - i : FM_EG_SUB;
		/* envelope at control rate, linear in between; Q16 level >> 13 = 1/256 oct */
		int32_t l = (int32_t)o->env.level;
		int32_t d = ((int32_t)fm_env_advance(&o->env, k) - l) / (int32_t)k;

		for (unsigned e = i + k; i < e; i++) {
			uint32_t p = ph >> 22;
			int32_t x;
			if (fb)
				p += (uint32_t)((f1 + f2) >> sh);
			else if (pm)
				p += (uint32_t)(pm[i] * 2);
			x = op_out(p & 0x3FFu, ((uint32_t)l >> 13) + att, zm, mm, sm);
			if (modulator) {
				f2 = f1;
				f1 = x;
				out[i] = x;
			} else
				out[i] += x;
			ph += inc;
			l += d;
		}
	}
	o->phase = ph;
	if (modulator) {
		v->fb1 = f1;
		v->fb2 = f2;
	}
}

static void render_voice(fm_voice_t *v, int32_t *mix, int32_t *modbuf, unsigned n, uint32_t am,
		int32_t vib_q16)
{
	fm_slot_t *m = &v->op[0], *c = &v->op[1];
	uint32_t minc = m->inc, cinc = c->inc;
	uint32_t matt = (m->atten + (m->am ? am : 0u)) << 3;	/* env units -> 1/256 oct */
	uint32_t catt = (c->atten + (c->am ? am : 0u)) << 3;

	if (m->vib)
		minc = (uint32_t)((int32_t)minc + (int32_t)(((int64_t)minc * vib_q16) >> 16));
	if (c->vib)
		cinc = (uint32_t)((int32_t)cinc + (int32_t)(((int64_t)cinc * vib_q16) >> 16));

	op_pass(v, m, minc, matt, NULL, modbuf, n, true);
	if (v->cnt) {
		/* additive: both operators are heard */
		for (unsigned i = 0; i < n; i++)
			mix[i] += modbuf[i];
		op_pass(v, c, cinc, catt, NULL, mix, n, false);
	} else
		op_pass(v, c, cinc, catt, modbuf, mix, n, false);

	/* done when what we hear has finished */
	if (c->env.stage == FM_EG_OFF && (!v->cnt || m->env.stage == FM_EG_OFF)) {
		v->active = false;
		v->keyed = false;
	}
}

void fm_synth_render(fm_synth_t *s, int16_t *out, unsigned n)
{
	uint32_t am;
	int32_t vib;

	if (n > FM_BLOCK_MAX)
		n = FM_BLOCK_MAX;
	memset(s->mix, 0, n * sizeof(s->mix[0]));

	/* LFOs, once per block: AM 1 dB (4.8 dB deep) triangle, VIB +-7 (14) cents */
	am = (tri16(s->am_phase) * (s->am_deep ? 26u : 5u)) >> 16;
	vib = (int32_t)tri16(s->vib_phase + 0x40000000u) * 2 - 65536;	/* -65536..65534 */
	vib = (vib * (s->vib_deep ? 530 : 265)) >> 16;			/* Q16 of 2^(c/1200)-1 */
	s->am_phase += s->am_inc * n;
	s->vib_phase += s->vib_inc * n;

	for (unsigned k = 0; k < FM_VOICES; k++)
		if (s->v[k].active)
			render_voice(&s->v[k], s->mix, s->modbuf, n, am, vib);

	for (unsigned i = 0; i < n; i++) {
		int32_t x = s->mix[i] << FM_MIX_SHIFT;
		out[i] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
	}
}
