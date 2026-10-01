/* Standard MIDI File player -- see fm_smf.h */
#include <string.h>
#include "fm_smf.h"

#define DEFAULT_TEMPO 500000u	/* us per quarter note (120 bpm) */
#define FRAME_DEN 256000000u	/* us * fs_q8 per frame */

static uint32_t be16(const uint8_t *p) { return ((uint32_t)p[0] << 8) | p[1]; }
static uint32_t be32(const uint8_t *p) { return (be16(p) << 16) | be16(p + 2); }

static bool vlq(const fm_smf_t *m, fm_smf_trk_t *t, uint32_t *v)
{
	uint32_t x = 0;

	for (unsigned i = 0; i < 4u; i++) {
		uint8_t b;
		if (t->pos >= t->end)
			return false;
		b = m->img[t->pos++];
		x = (x << 7) | (b & 0x7Fu);
		if (!(b & 0x80u)) {
			*v = x;
			return true;
		}
	}
	return false;
}

/* read the delta time before the track's next event */
static void trk_next(const fm_smf_t *m, fm_smf_trk_t *t)
{
	uint32_t d;

	if (!vlq(m, t, &d))
		t->done = 1;
	else
		t->tick += d;
}

/* find the track chunks; state at the start of the song */
static int init_tracks(fm_smf_t *m)
{
	uint32_t off = 8u + be32(m->img + 4);
	unsigned n = 0;

	memset(&m->st, 0, sizeof(m->st));
	m->st.tempo = DEFAULT_TEMPO;
	while (off + 8u <= m->len && n < m->ntrk) {
		uint32_t clen = be32(m->img + off + 4);
		uint32_t start = off + 8u;
		uint32_t end = (clen > m->len - start) ? m->len : start + clen;	/* truncated: play what is there */

		if (!memcmp(m->img + off, "MTrk", 4)) {
			if (n >= FM_SMF_MAX_TRACKS)
				return FM_SMF_E_TRACKS;
			m->st.trk[n].pos = start;
			m->st.trk[n].end = end;
			trk_next(m, &m->st.trk[n]);
			n++;
		}
		if (end >= m->len)
			break;
		off = end;
	}
	if (!n)
		return FM_SMF_E_SHORT;
	m->ntrk = (uint16_t)n;
	return FM_SMF_OK;
}

static void set_wait(fm_smf_t *m, uint32_t dt)
{
	uint64_t us = (uint64_t)dt * (m->smpte ? m->tick_num : m->st.tempo) + m->us_frac;
	uint64_t whole = us / m->tick_den, f, w;

	m->us_frac = us % m->tick_den;
	f = whole * m->fs_q8 + m->fr_frac;
	w = f / FRAME_DEN;
	m->fr_frac = f % FRAME_DEN;
	m->wait = w > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)w;
	if (w)
		m->moved = true;
}

/* track with the next event; NULL at the end of the song */
static fm_smf_trk_t *pick(fm_smf_t *m)
{
	fm_smf_trk_t *best = NULL;

	if (m->format == 2u) {
		while (m->st.cur < m->ntrk && m->st.trk[m->st.cur].done) {
			m->st.cur++;
			m->st.tick = 0;		/* each track keeps its own time from 0 */
		}
		return m->st.cur < m->ntrk ? &m->st.trk[m->st.cur] : NULL;
	}
	for (unsigned i = 0; i < m->ntrk; i++) {
		fm_smf_trk_t *t = &m->st.trk[i];
		if (!t->done && (!best || t->tick < best->tick))
			best = t;
	}
	return best;
}

static void jump(fm_smf_t *m, fm_synth_t *s)
{
	if (!m->moved) {			/* the loop holds no time: stop rather than spin */
		m->ended = true;
		return;
	}
	m->moved = false;
	if (m->loops > 0)
		m->loops--;
	if (m->have_loop)
		m->st = m->loop_st;
	else
		(void)init_tracks(m);
	if (s)
		fm_synth_all_off(s);
}

/* one event of track t (at the current tick) */
static void event(fm_smf_t *m, fm_synth_t *s, fm_smf_trk_t *t)
{
	const uint8_t *img = m->img;
	uint8_t st, d1, d2 = 0;
	uint32_t len;
	bool mark = false, loop_end = false;

	if (t->pos >= t->end) {
		t->done = 1;
		return;
	}
	st = img[t->pos];
	if (st & 0x80u)
		t->pos++;
	else if (t->rs)
		st = t->rs;
	else {				/* data with no status: corrupt track */
		t->done = 1;
		m->skipped++;
		return;
	}

	if (st == 0xFFu) {		/* meta */
		uint8_t type;
		if (t->pos >= t->end) {
			t->done = 1;
			return;
		}
		type = img[t->pos++];
		if (!vlq(m, t, &len) || len > t->end - t->pos) {
			t->done = 1;
			return;
		}
		if (type == 0x2Fu) {	/* end of track */
			t->done = 1;
			return;
		}
		if (type == 0x51u && len >= 3u) {
			uint32_t tempo = ((uint32_t)img[t->pos] << 16) | be16(img + t->pos + 1);
			m->st.tempo = tempo ? tempo : 1u;
		}
		t->pos += len;
	} else if (st == 0xF0u || st == 0xF7u) {	/* SysEx (data excludes the F0) */
		const uint8_t *d;
		if (!vlq(m, t, &len) || len > t->end - t->pos) {
			t->done = 1;
			return;
		}
		d = img + t->pos;
		t->pos += len;
		if (st == 0xF0u && ((len == 5u && d[0] == 0x7Eu && d[2] == 0x09u && d[3] == 0x01u) ||
				(len == 10u && d[0] == 0x41u && d[2] == 0x42u && d[3] == 0x12u && d[4] == 0x40u &&
				 d[5] == 0x00u && d[6] == 0x7Fu))) {
			if (s)
				fm_synth_reset(s);	/* GM System On / GS Reset */
		} else
			m->skipped++;
	} else if (st > 0xF0u) {	/* not valid in a file */
		t->done = 1;
		m->skipped++;
		return;
	} else {			/* channel message */
		unsigned n = ((st & 0xE0u) == 0xC0u) ? 1u : 2u;
		if (t->end - t->pos < n) {
			t->done = 1;
			return;
		}
		t->rs = st;
		d1 = img[t->pos];
		if (n > 1u)
			d2 = img[t->pos + 1u];
		t->pos += n;
		if ((st & 0xF0u) == 0xB0u) {
			mark = (d1 == 111u || d1 == 116u) && !m->have_loop;
			loop_end = d1 == 117u && m->have_loop && m->loops;
		}
		if (s) {
			fm_synth_midi(s, st, d1, d2);
			if ((st & 0xF0u) == 0x90u && d2)
				m->notes++;
		}
	}
	trk_next(m, t);
	if (mark) {
		m->have_loop = true;
		m->loop_st = m->st;
	}
	if (loop_end)
		jump(m, s);
}

/* run events until time passes (sets wait) or the song ends */
static void run(fm_smf_t *m, fm_synth_t *s)
{
	while (!m->wait && !m->ended) {
		fm_smf_trk_t *t = pick(m);

		if (!t) {
			if (m->loops)
				jump(m, s);
			else
				m->ended = true;
		} else if (t->tick > m->st.tick) {
			set_wait(m, t->tick - m->st.tick);
			m->st.tick = t->tick;
		} else
			event(m, s, t);
	}
}

static void restart(fm_smf_t *m)
{
	(void)init_tracks(m);
	m->have_loop = false;
	m->wait = 0;
	m->us_frac = 0;
	m->fr_frac = 0;
	m->frames = 0;
	m->ended = false;
	m->notes = 0;
	m->skipped = 0;
	m->moved = false;
}

int fm_smf_open(fm_smf_t *m, const uint8_t *img, uint32_t len, uint32_t fs_q8)
{
	uint32_t div, ms = 0;
	int rc;

	memset(m, 0, sizeof(*m));
	if (len < 14u || memcmp(img, "MThd", 4) || be32(img + 4) < 6u)
		return FM_SMF_E_MAGIC;
	if (be32(img + 4) > len - 8u)
		return FM_SMF_E_SHORT;
	m->img = img;
	m->len = len;
	m->format = (uint16_t)be16(img + 8);
	m->ntrk = (uint16_t)be16(img + 10);
	div = be16(img + 12);
	if (m->format > 2u || !m->ntrk)
		return FM_SMF_E_FORMAT;
	if (div & 0x8000u) {		/* SMPTE: -frames per second, ticks per frame */
		unsigned fps = 256u - (div >> 8), tpf = div & 0xFFu;
		m->smpte = true;
		m->tick_num = fps == 29u ? 1001000u : 1000000u;	/* 29 = 29.97 drop frame */
		m->tick_den = (fps == 29u ? 30u : fps) * tpf;
	} else
		m->tick_den = div;
	if (!m->tick_den)
		return FM_SMF_E_FORMAT;
	rc = init_tracks(m);
	if (rc)
		return rc;

	/* length: a dry pass at 1000 "Hz", then back to the start */
	m->fs_q8 = 1000u << 8;
	while (!m->ended) {
		run(m, NULL);
		ms += m->wait;
		m->wait = 0;
	}
	m->length_ms = ms;
	m->fs_q8 = fs_q8;
	restart(m);
	return FM_SMF_OK;
}

void fm_smf_loop(fm_smf_t *m, int count)
{
	m->loops = count;
}

void fm_smf_render(fm_smf_t *m, fm_synth_t *s, int16_t *out, unsigned n)
{
	while (n) {
		unsigned k;

		run(m, s);
		k = n < FM_BLOCK_MAX ? n : FM_BLOCK_MAX;
		if (m->wait && m->wait < k)
			k = m->wait;
		fm_synth_render(s, out, k);
		if (m->wait)
			m->wait -= k;
		if (!m->ended)
			m->frames += k;
		out += k;
		n -= k;
	}
}

uint32_t fm_smf_pos_ms(const fm_smf_t *m)
{
	return (uint32_t)((uint64_t)m->frames * 256000u / m->fs_q8);
}
