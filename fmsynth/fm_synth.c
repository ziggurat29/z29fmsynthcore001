/* Polyphonic 2-operator FM synth on the OPL2 register core -- see fm_synth.h */
#include <string.h>
#include "fm_synth.h"

/* A4 = 440: Q8 Hz of notes 120..131; lower octaves shift right */
static const uint32_t s_note_top[12] = {
	2143237u, 2270680u, 2405702u, 2548752u, 2700309u, 2860878u,
	3030994u, 3211227u, 3402176u, 3604480u, 3818814u, 4045892u,
};

uint32_t fm_note_freq_q8(unsigned note)
{
	if (note > 127u)
		note = 127u;
	return s_note_top[note % 12u] >> (10u - note / 12u);
}

static void wr(fm_synth_t *s, unsigned reg, unsigned val)
{
	fm_opl_write(&s->opl, (uint8_t)reg, (uint8_t)val);
}

void fm_synth_init(fm_synth_t *s, uint32_t fs_q8)
{
	memset(s, 0, sizeof(*s));
	fm_opl_init(&s->opl, fs_q8);
	wr(s, 0x01, 0x20);	/* enable waveform select, as AdLib drivers do */
	s->nvoices = FM_VOICES;
}

void fm_synth_program(fm_synth_t *s, unsigned chan, const fm_patch_t *p)
{
	if (chan < FM_CHANNELS)
		s->prog[chan] = p;
}

/* TL byte (KSL kept) with extra attenuation in 0.75 dB steps */
static unsigned tl_add(unsigned ksltl, unsigned add)
{
	unsigned tl = (ksltl & 0x3Fu) + add;
	return (ksltl & 0xC0u) | (tl > 63u ? 63u : tl);
}

/* patch -> one OPL channel's operator and C0 registers; velatt on the heard operator(s) */
static void write_patch(fm_synth_t *s, unsigned c, const uint8_t *r, unsigned velatt)
{
	for (unsigned k = 0; k < 2; k++) {
		unsigned off = fm_opl_slot_off(c, k);
		unsigned tl = r[FM_P_MKSLTL + k];
		if (k == 1 || (r[FM_P_FBCNT] & 1u))
			tl = tl_add(tl, velatt);
		wr(s, 0x20 + off, r[FM_P_MCHAR + k]);
		wr(s, 0x40 + off, tl);
		wr(s, 0x60 + off, r[FM_P_MARDR + k]);
		wr(s, 0x80 + off, r[FM_P_MSLRR + k]);
		wr(s, 0xE0 + off, r[FM_P_MWAVE + k]);
	}
	wr(s, 0xC0 + c, r[FM_P_FBCNT] & 0x0Fu);
}

static void key_off(fm_synth_t *s, unsigned c)
{
	s->v[c].keyed = false;
	wr(s, 0xB0 + c, fm_opl_reg(&s->opl, (uint8_t)(0xB0 + c)) & ~0x20u);
}

static unsigned pick_voice(fm_synth_t *s, unsigned chan, unsigned note)
{
	unsigned i, best = FM_VOICES;

	/* same note still sounding on this channel: retrigger it */
	for (i = 0; i < s->nvoices; i++)
		if (fm_opl_sounding(&s->opl, i) && s->v[i].chan == chan && s->v[i].note == note)
			return i;
	for (i = 0; i < s->nvoices; i++)
		if (!fm_opl_sounding(&s->opl, i))
			return i;
	/* steal: oldest released voice, else oldest */
	for (i = 0; i < s->nvoices; i++) {
		const fm_voice_t *v = &s->v[i], *b = &s->v[best < FM_VOICES ? best : i];
		if (best == FM_VOICES || (v->keyed == b->keyed ? (int32_t)(v->age - b->age) < 0 : !v->keyed))
			best = i;
	}
	s->steals++;
	return best;
}

void fm_synth_note_on(fm_synth_t *s, unsigned chan, unsigned note, unsigned vel)
{
	const fm_patch_t *p;
	unsigned c, block, fnum;

	if (chan >= FM_CHANNELS || note > 127u)
		return;
	if (!vel) {
		fm_synth_note_off(s, chan, note);
		return;
	}
	if (vel > 127u)
		vel = 127u;
	p = s->prog[chan] ? s->prog[chan] : &g_fm_patches[0].p;
	c = pick_voice(s, chan, note);

	/* a sounding voice releases first, so key-on is an edge: attack from where it is */
	if (fm_opl_reg(&s->opl, (uint8_t)(0xB0 + c)) & 0x20u)
		key_off(s, c);
	/* velocity: 0.75 dB (one TL step) per 3 below 127 */
	write_patch(s, c, p->r, (127u - vel) / 3u);
	fm_opl_freq_to_fnum(fm_note_freq_q8(note), &block, &fnum);
	wr(s, 0xA0 + c, fnum & 0xFFu);
	wr(s, 0xB0 + c, 0x20u | (block << 2) | (fnum >> 8));

	s->v[c].chan = (uint8_t)chan;
	s->v[c].note = (uint8_t)note;
	s->v[c].age = ++s->age;
	s->v[c].keyed = true;
}

void fm_synth_note_off(fm_synth_t *s, unsigned chan, unsigned note)
{
	for (unsigned i = 0; i < s->nvoices; i++)
		if (s->v[i].keyed && s->v[i].chan == chan && s->v[i].note == note)
			key_off(s, i);
}

void fm_synth_all_off(fm_synth_t *s)
{
	for (unsigned i = 0; i < s->nvoices; i++)
		if (s->v[i].keyed)
			key_off(s, i);
	if (s->nvoices < FM_VOICES)
		wr(s, 0xBD, fm_opl_reg(&s->opl, 0xBD) & ~0x1Fu);
}

void fm_synth_silence(fm_synth_t *s)
{
	fm_opl_silence(&s->opl);
	for (unsigned i = 0; i < FM_VOICES; i++)
		s->v[i].keyed = false;
}

unsigned fm_synth_active(const fm_synth_t *s)
{
	unsigned n = 0;
	for (unsigned i = 0; i < FM_VOICES; i++)
		n += fm_opl_sounding(&s->opl, i);
	return n;
}

/* ---- rhythm mode ---- */

/* built-in drum sounds: operator registers 0x20, 0x40, 0x60, 0x80, 0xE0 by
 * (channel, operator). Percussive (EGT 0): they decay while keyed. */
static const struct {
	uint8_t ch, op, r[5];
} s_drum_ops[] = {
	{ 6, 0, { 0x01, 0x10, 0xF9, 0x09, 0x00 } },	/* bass drum modulator: fast-fading thump */
	{ 6, 1, { 0x01, 0x00, 0xF6, 0x68, 0x00 } },	/* bass drum carrier */
	{ 7, 0, { 0x01, 0x00, 0xF9, 0x09, 0x00 } },	/* hi-hat: short */
	{ 7, 1, { 0x01, 0x00, 0xF7, 0x57, 0x00 } },	/* snare */
	{ 8, 0, { 0x01, 0x00, 0xF6, 0x46, 0x00 } },	/* tom */
	{ 8, 1, { 0x01, 0x00, 0xF5, 0x05, 0x00 } },	/* top cymbal: long */
};
/* pitch per channel (Q8 Hz): bass drum; hi-hat + snare; tom + cymbal */
static const uint32_t s_drum_hz_q8[3] = { 60u << 8, 523u << 8, 196u << 8 };

/* drum -> 0xBD bit, and the (channel, operator) whose TL takes the velocity */
static const struct {
	uint8_t bit, ch, op;
} s_drum_map[FM_DRUMS] = {
	{ FM_RHY_BD, 6, 1 }, { FM_RHY_SD, 7, 1 }, { FM_RHY_TOM, 8, 0 }, { FM_RHY_TC, 8, 1 }, { FM_RHY_HH, 7, 0 },
};

void fm_synth_rhythm(fm_synth_t *s, bool on)
{
	uint8_t bd = fm_opl_reg(&s->opl, 0xBD) & 0xC0u;	/* keep LFO depths */
	unsigned i, block, fnum;

	if (!on) {
		wr(s, 0xBD, bd);
		s->nvoices = FM_VOICES;
		return;
	}
	for (i = 6; i < FM_VOICES; i++)
		key_off(s, i);
	for (i = 0; i < sizeof(s_drum_ops) / sizeof(s_drum_ops[0]); i++) {
		unsigned off = fm_opl_slot_off(s_drum_ops[i].ch, s_drum_ops[i].op);
		wr(s, 0x20 + off, s_drum_ops[i].r[0]);
		wr(s, 0x40 + off, s_drum_ops[i].r[1]);
		wr(s, 0x60 + off, s_drum_ops[i].r[2]);
		wr(s, 0x80 + off, s_drum_ops[i].r[3]);
		wr(s, 0xE0 + off, s_drum_ops[i].r[4]);
	}
	wr(s, 0xC6, 0x0C);	/* bass drum: FM, feedback 6 */
	wr(s, 0xC7, 0x00);
	wr(s, 0xC8, 0x00);
	for (i = 0; i < 3; i++) {
		fm_opl_freq_to_fnum(s_drum_hz_q8[i], &block, &fnum);
		wr(s, 0xA6 + i, fnum & 0xFFu);
		wr(s, 0xB6 + i, (block << 2) | (fnum >> 8));	/* no channel key: 0xBD keys them */
	}
	wr(s, 0xBD, bd | FM_RHY_ON);
	s->nvoices = 6;
}

void fm_synth_drum(fm_synth_t *s, unsigned drum, unsigned vel)
{
	uint8_t bd = fm_opl_reg(&s->opl, 0xBD);
	unsigned off, base = 0;

	if (drum >= FM_DRUMS || !(bd & FM_RHY_ON) || !vel)
		return;
	if (vel > 127u)
		vel = 127u;
	off = fm_opl_slot_off(s_drum_map[drum].ch, s_drum_map[drum].op);
	for (unsigned i = 0; i < sizeof(s_drum_ops) / sizeof(s_drum_ops[0]); i++)
		if (s_drum_ops[i].ch == s_drum_map[drum].ch && s_drum_ops[i].op == s_drum_map[drum].op)
			base = s_drum_ops[i].r[1];
	wr(s, 0x40 + off, tl_add(base, (127u - vel) / 3u));
	/* key bit off then on: a fresh hit even if still keyed */
	wr(s, 0xBD, bd & ~s_drum_map[drum].bit);
	wr(s, 0xBD, bd | s_drum_map[drum].bit);
}
