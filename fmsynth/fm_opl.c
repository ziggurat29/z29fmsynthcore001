/* OPL2 register-level FM core -- see fm_opl.h */
#include <string.h>
#include "fm_op.h"
#include "fm_opl.h"

/* MULT register -> multiple * 2 */
static const uint8_t s_mul2[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };

/* KSL: attenuation by F-number top 4 bits, 0.75 dB units as if block were 8;
 * each block lower is 6 dB less (YM3812 manual table). */
static const uint8_t s_ksl_rom[16] = { 0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64 };
/* KSL register 1..3 = 3, 1.5, 6 dB/octave: shift of the 6 dB/octave value */
static const uint8_t s_ksl_shift[4] = { 0, 1, 2, 0 };

/* phase increment per output sample for F-number, block and MULT */
static uint32_t calc_inc(const fm_opl_t *o, unsigned fnum, unsigned block, unsigned mul2)
{
	return (uint32_t)(((uint64_t)((uint32_t)fnum << block) * mul2 * o->k_inc) >> 16);
}

void fm_opl_freq_to_fnum(uint32_t freq_q8, unsigned *block, unsigned *fnum)
{
	const uint64_t den = (uint64_t)FM_OPL_CLOCK_HZ * 256u;
	unsigned b = 0;
	uint64_t f;

	for (;;) {
		/* fnum = f * 2^(20 - b) / 49716, rounded */
		f = (((uint64_t)freq_q8 << (20u - b)) + den / 2u) / den;
		if (f < 1024u || b == 7u)
			break;
		b++;
	}
	*block = b;
	*fnum = f > 1023u ? 1023u : (unsigned)f;
}

/* recompute a slot from its registers and its channel's frequency */
static void slot_update(fm_opl_t *o, unsigned c, unsigned k)
{
	fm_chan_t *ch = &o->ch[c];
	fm_slot_t *s = &ch->op[k];
	unsigned off = fm_opl_slot_off(c, k);
	uint8_t r20 = o->reg[0x20 + off], r40 = o->reg[0x40 + off];
	uint8_t r60 = o->reg[0x60 + off], r80 = o->reg[0x80 + off];
	unsigned keycode = ch->block * 2u + ((ch->fnum >> ((o->reg[0x08] & 0x40u) ? 8u : 9u)) & 1u);
	unsigned ks = (r20 & 0x10u) ? keycode : keycode >> 2;
	unsigned att = (r40 & 0x3Fu) * 4u;	/* TL: 0.75 dB = 4 units */
	unsigned ksl = r40 >> 6;
	unsigned wave = (o->reg[0x01] & 0x20u) ? o->reg[0xE0 + off] & 3u : 0u;
	uint8_t ar = fm_env_rate(r60 >> 4, ks), dr = fm_env_rate(r60 & 15u, ks), rr = fm_env_rate(r80 & 15u, ks);
	bool hold = (r20 & 0x20u) != 0;
	fm_env_t *e = &s->env;

	s->inc = calc_inc(o, ch->fnum, ch->block, s_mul2[r20 & 15u]);

	if (ksl) {
		int kv = (int)s_ksl_rom[ch->fnum >> 6] * 4 - (8 - (int)ch->block) * 32;
		if (kv > 0)
			att += (unsigned)kv >> s_ksl_shift[ksl];
	}
	s->atten = (uint16_t)att;

	/* waves as masks on the 10-bit phase (see fm_wave_atten):
	 * 0 sine, 1 half (zero 2nd half), 2 abs (no sign), 3 quarter (zero odd quarters, no mirror) */
	switch (wave) {
	case 1:  s->zmask = 0x200u; s->mmask = 0x100u; s->smask = 0;      break;
	case 2:  s->zmask = 0;      s->mmask = 0x100u; s->smask = 0;      break;
	case 3:  s->zmask = 0x100u; s->mmask = 0;      s->smask = 0;      break;
	default: s->zmask = 0;      s->mmask = 0x100u; s->smask = 0x200u; break;
	}

	if (e->fs_q8 != o->fs_q8 || e->ar != ar || e->dr != dr || e->rr != rr || e->hold != hold
			|| e->sl != ((r80 >> 4) == 15u ? 31u * 16u : (r80 >> 4) * 16u)) {
		fm_env_setup(e, o->fs_q8, ar, dr, rr, r80 >> 4, hold);
		if (e->stage == FM_EG_SUSTAIN && !hold)
			e->stage = FM_EG_RELEASE;	/* EGT cleared: decay on at RR */
		fm_env_retune(e);
	}
}

static void chan_update(fm_opl_t *o, unsigned c)
{
	fm_chan_t *ch = &o->ch[c];

	ch->fnum = (uint16_t)(o->reg[0xA0 + c] | ((o->reg[0xB0 + c] & 3u) << 8));
	ch->block = (uint8_t)((o->reg[0xB0 + c] >> 2) & 7u);
	slot_update(o, c, 0);
	slot_update(o, c, 1);
}

/* key bit on/off; the slot is keyed while any bit is set. Key-on restarts the
 * phase and attacks from the current level, like the chip. */
static void slot_key(fm_slot_t *s, uint8_t bit, bool on)
{
	uint8_t old = s->key;

	s->key = (uint8_t)(on ? old | bit : old & ~bit);
	if (!old && s->key) {
		s->phase = 0;
		fm_env_key_on(&s->env);
	} else if (old && !s->key)
		fm_env_key_off(&s->env);
}

static void rhythm_keys(fm_opl_t *o, uint8_t v)
{
	bool on = (v & FM_RHY_ON) != 0;

	slot_key(&o->ch[7].op[0], 2, on && (v & FM_RHY_HH));
	slot_key(&o->ch[8].op[1], 2, on && (v & FM_RHY_TC));
	slot_key(&o->ch[8].op[0], 2, on && (v & FM_RHY_TOM));
	slot_key(&o->ch[7].op[1], 2, on && (v & FM_RHY_SD));
	slot_key(&o->ch[6].op[0], 2, on && (v & FM_RHY_BD));
	slot_key(&o->ch[6].op[1], 2, on && (v & FM_RHY_BD));
}

void fm_opl_init(fm_opl_t *o, uint32_t fs_q8)
{
	memset(o, 0, sizeof(*o));
	o->fs_q8 = fs_q8;
	o->k_inc = (uint32_t)(((uint64_t)FM_OPL_CLOCK_HZ << 35) / fs_q8);
	o->clk_q16 = (uint32_t)(((uint64_t)FM_OPL_CLOCK_HZ << 24) / fs_q8);
	o->noise = 1;
	for (unsigned c = 0; c < FM_OPL_CHANNELS; c++)
		for (unsigned k = 0; k < 2; k++) {
			o->ch[c].op[k].env.level = FM_EG_MAX << 16;
			slot_update(o, c, k);
		}
}

void fm_opl_write(fm_opl_t *o, uint8_t reg, uint8_t val)
{
	uint8_t old = o->reg[reg];
	unsigned c;

	o->reg[reg] = val;
	switch (reg & 0xE0u) {
	case 0x20:
	case 0x40:
	case 0x60:
	case 0x80:
	case 0xE0: {
		unsigned off = reg & 0x1Fu;
		if (off < 0x16u && (off & 7u) < 6u)
			slot_update(o, (off >> 3) * 3u + (off & 7u) % 3u, (off & 7u) / 3u);
		break;
	}
	case 0xA0:
		if (reg == 0xBD) {
			rhythm_keys(o, val);
			break;
		}
		c = reg & 0x0Fu;
		if (c >= FM_OPL_CHANNELS)
			break;
		chan_update(o, c);
		if (reg & 0x10u) {	/* 0xB0: key */
			slot_key(&o->ch[c].op[0], 1, (val & 0x20u) != 0);
			slot_key(&o->ch[c].op[1], 1, (val & 0x20u) != 0);
		}
		break;
	case 0xC0:
		c = reg & 0x1Fu;
		if (c < FM_OPL_CHANNELS) {
			o->ch[c].fb = (uint8_t)((val >> 1) & 7u);
			o->ch[c].cnt = (uint8_t)(val & 1u);
		}
		break;
	default:
		/* WSE (0x01 bit 5) or NTS (0x08 bit 6) changed: every slot */
		if ((reg == 0x01 && ((old ^ val) & 0x20u)) || (reg == 0x08 && ((old ^ val) & 0x40u)))
			for (c = 0; c < FM_OPL_CHANNELS; c++)
				chan_update(o, c);
		break;
	}
}

void fm_opl_silence(fm_opl_t *o)
{
	for (unsigned c = 0; c < FM_OPL_CHANNELS; c++) {
		o->reg[0xB0 + c] &= (uint8_t)~0x20u;
		for (unsigned k = 0; k < 2; k++) {
			fm_slot_t *s = &o->ch[c].op[k];
			s->key = 0;
			s->env.stage = FM_EG_OFF;
			s->env.level = FM_EG_MAX << 16;
			s->env.step = 0;
		}
	}
	o->reg[0xBD] &= (uint8_t)~0x1Fu;
}

static bool rhythm_on(const fm_opl_t *o)
{
	return (o->reg[0xBD] & FM_RHY_ON) != 0;
}

bool fm_opl_sounding(const fm_opl_t *o, unsigned c)
{
	const fm_chan_t *ch;
	bool mod, car;

	if (c >= FM_OPL_CHANNELS)
		return false;
	ch = &o->ch[c];
	mod = ch->op[0].env.stage != FM_EG_OFF;
	car = ch->op[1].env.stage != FM_EG_OFF;
	if (rhythm_on(o) && c >= 6u)
		return c == 6u ? car : mod || car;
	return car || (ch->cnt && mod);
}

/* ---- rendering ---- */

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
 *   modulator: self-feedback (ch->fb), writes out[]
 *   carrier:   phase modulation from pm[] (NULL = none), adds into out[] */
FM_INLINE void op_pass(fm_chan_t *ch, fm_slot_t *o, uint32_t inc, uint32_t att,
		const int32_t *pm, int32_t *out, unsigned n, const bool modulator)
{
	uint32_t ph = o->phase, zm = o->zmask, mm = o->mmask, sm = o->smask;
	unsigned sh = ch->fb ? 8u - ch->fb : 0u;
	bool fb = modulator && ch->fb;
	int32_t f1 = ch->fb1, f2 = ch->fb2;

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
		ch->fb1 = f1;
		ch->fb2 = f2;
	}
}

typedef struct {
	uint32_t am;		/* tremolo, 0.1875 dB units */
	unsigned vpos;		/* vibrato step 0..7 */
	unsigned vsh;		/* vibrato depth shift: 0 deep (14 cents), 1 shallow (7 cents) */
} lfo_t;

/* slot increment and attenuation (1/256 octave) with the LFOs applied */
static void slot_mod(const fm_opl_t *o, const fm_chan_t *ch, const fm_slot_t *s, uint8_t r20,
		const lfo_t *lfo, uint32_t *inc, uint32_t *att)
{
	*inc = s->inc;
	if ((r20 & 0x40u) && (lfo->vpos & 3u)) {
		/* vibrato: F-number +- (fnum >> 7) in 8 steps (0, 1/2, 1, 1/2, 0, -1/2, ...) */
		unsigned r = ((ch->fnum >> 7) & 7u) >> ((lfo->vpos & 1u) + lfo->vsh);
		if (r) {
			unsigned f = (lfo->vpos & 4u) ? ch->fnum - r : ch->fnum + r;
			*inc = calc_inc(o, f, ch->block, s_mul2[r20 & 15u]);
		}
	}
	*att = ((uint32_t)s->atten + ((r20 & 0x80u) ? lfo->am : 0u)) << 3;
}

/* a channel that is not heard: keep envelopes and phases moving */
static void chan_idle(fm_chan_t *ch, unsigned n)
{
	for (unsigned k = 0; k < 2; k++) {
		fm_slot_t *s = &ch->op[k];
		if (s->env.stage != FM_EG_OFF)
			(void)fm_env_advance(&s->env, n);
		s->phase += s->inc * n;
	}
}

/* 2-op channel; bd: rhythm-mode bass drum (only the carrier is heard) */
static void render_chan(fm_opl_t *o, unsigned c, unsigned n, const lfo_t *lfo, bool bd)
{
	fm_chan_t *ch = &o->ch[c];
	fm_slot_t *m = &ch->op[0], *s = &ch->op[1];
	uint32_t minc, matt, cinc, catt;

	slot_mod(o, ch, m, o->reg[0x20 + fm_opl_slot_off(c, 0)], lfo, &minc, &matt);
	slot_mod(o, ch, s, o->reg[0x20 + fm_opl_slot_off(c, 1)], lfo, &cinc, &catt);

	op_pass(ch, m, minc, matt, NULL, o->modbuf, n, true);
	if (ch->cnt) {
		/* additive: both operators are heard (bass drum: carrier only) */
		if (!bd)
			for (unsigned i = 0; i < n; i++)
				o->mix[i] += o->modbuf[i];
		op_pass(ch, s, cinc, catt, NULL, o->mix, n, false);
	} else
		op_pass(ch, s, cinc, catt, o->modbuf, o->mix, n, false);
}

/* rhythm mode: hi-hat, snare (channel 7), tom, top cymbal (channel 8).
 * HH and TC phases mix bits of the HH (ch 7 mod) and TC (ch 8 car) phase
 * counters; HH and SD add the noise LFSR. Each is heard at double level. */
static void render_rhythm(fm_opl_t *o, unsigned n, const lfo_t *lfo)
{
	fm_slot_t *sl[4] = { &o->ch[7].op[0], &o->ch[7].op[1], &o->ch[8].op[0], &o->ch[8].op[1] };
	const fm_chan_t *chs[4] = { &o->ch[7], &o->ch[7], &o->ch[8], &o->ch[8] };
	uint32_t inc[4], att[4], ph[4], noise = o->noise;
	int32_t lv[4], dl[4];
	unsigned j;

	for (j = 0; j < 4; j++) {
		unsigned c = 7u + (j >> 1);
		slot_mod(o, chs[j], sl[j], o->reg[0x20 + fm_opl_slot_off(c, j & 1u)], lfo, &inc[j], &att[j]);
		ph[j] = sl[j]->phase;
	}
	if (sl[0]->env.stage == FM_EG_OFF && sl[1]->env.stage == FM_EG_OFF
			&& sl[2]->env.stage == FM_EG_OFF && sl[3]->env.stage == FM_EG_OFF) {
		for (j = 0; j < 4; j++)
			sl[j]->phase = ph[j] + inc[j] * n;
		return;
	}

	for (unsigned i = 0; i < n;) {
		unsigned k = n - i < FM_EG_SUB ? n - i : FM_EG_SUB;
		for (j = 0; j < 4; j++) {
			lv[j] = (int32_t)sl[j]->env.level;
			dl[j] = ((int32_t)fm_env_advance(&sl[j]->env, k) - lv[j]) / (int32_t)k;
		}
		for (unsigned e = i + k; i < e; i++) {
			uint32_t hh = ph[0] >> 22, tc = ph[3] >> 22, nb = noise & 1u;
			uint32_t rx = (((hh >> 2) ^ (hh >> 7)) | ((hh >> 3) ^ (tc >> 5)) | ((tc >> 3) ^ (tc >> 5))) & 1u;
			uint32_t b8 = (hh >> 8) & 1u;
			int32_t x;

			x = op_out((rx << 9) | ((rx ^ nb) ? 0xD0u : 0x34u), ((uint32_t)lv[0] >> 13) + att[0],
					sl[0]->zmask, sl[0]->mmask, sl[0]->smask);
			x += op_out((b8 << 9) | ((b8 ^ nb) << 8), ((uint32_t)lv[1] >> 13) + att[1],
					sl[1]->zmask, sl[1]->mmask, sl[1]->smask);
			x += op_out(ph[2] >> 22, ((uint32_t)lv[2] >> 13) + att[2],
					sl[2]->zmask, sl[2]->mmask, sl[2]->smask);
			x += op_out((rx << 9) | 0x80u, ((uint32_t)lv[3] >> 13) + att[3],
					sl[3]->zmask, sl[3]->mmask, sl[3]->smask);
			o->mix[i] += 2 * x;

			for (j = 0; j < 4; j++) {
				ph[j] += inc[j];
				lv[j] += dl[j];
			}
			/* 23-bit LFSR, taps 0 and 14 */
			noise = (noise >> 1) | ((((noise >> 14) ^ noise) & 1u) << 22);
		}
	}
	for (j = 0; j < 4; j++)
		sl[j]->phase = ph[j];
	o->noise = noise;
}

void fm_opl_render(fm_opl_t *o, int16_t *out, unsigned n)
{
	uint8_t bd = o->reg[0xBD];
	unsigned c, pos, d;
	lfo_t lfo;

	if (n > FM_BLOCK_MAX)
		n = FM_BLOCK_MAX;
	memset(o->mix, 0, n * sizeof(o->mix[0]));

	/* LFOs from the chip-sample counters, once per block:
	 * tremolo: triangle over 210 steps of 64 chip samples (3.7 Hz), 4.8 / 1 dB deep
	 * vibrato: 8 steps of 1024 chip samples (6.1 Hz) */
	pos = o->trem_cnt >> 6;
	lfo.am = (pos < 105u ? pos : 210u - pos) >> ((bd & 0x80u) ? 2u : 4u);
	lfo.vpos = o->vib_cnt >> 10;
	lfo.vsh = (bd & 0x40u) ? 0u : 1u;
	o->clk_frac += o->clk_q16 * n;
	d = o->clk_frac >> 16;
	o->clk_frac &= 0xFFFFu;
	o->trem_cnt = (uint16_t)((o->trem_cnt + d) % (210u * 64u));
	o->vib_cnt = (uint16_t)((o->vib_cnt + d) & 8191u);

	if (bd & FM_RHY_ON) {
		/* bass drum first, alone in mix[], so it can be doubled */
		if (fm_opl_sounding(o, 6)) {
			render_chan(o, 6, n, &lfo, true);
			for (unsigned i = 0; i < n; i++)
				o->mix[i] *= 2;
		} else
			chan_idle(&o->ch[6], n);
		render_rhythm(o, n, &lfo);
	}
	for (c = 0; c < ((bd & FM_RHY_ON) ? 6u : FM_OPL_CHANNELS); c++) {
		if (fm_opl_sounding(o, c))
			render_chan(o, c, n, &lfo, false);
		else
			chan_idle(&o->ch[c], n);
	}

	for (unsigned i = 0; i < n; i++) {
		int32_t x = o->mix[i] << FM_MIX_SHIFT;
		out[i] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
	}
}
