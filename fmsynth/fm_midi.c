/* MIDI byte-stream parser -- see fm_midi.h */
#include <string.h>
#include "fm_midi.h"

#define NO_SYSEX 0xFFu

void fm_midi_in_init(fm_midi_in_t *p)
{
	memset(p, 0, sizeof(*p));
	p->sxn = NO_SYSEX;
}

static void sysex_end(fm_midi_in_t *p, fm_synth_t *s)
{
	/* GM System On: 7E <device> 09 01 */
	if (p->sxn == 4u && p->sx[0] == 0x7Eu && p->sx[2] == 0x09u && p->sx[3] == 0x01u)
		fm_synth_reset(s);
	p->sxn = NO_SYSEX;
}

void fm_midi_in_byte(fm_midi_in_t *p, fm_synth_t *s, uint8_t b)
{
	if (b >= 0xF8u)		/* realtime: clock, start, stop, active sensing, reset */
		return;
	if (b & 0x80u) {
		if (p->sxn != NO_SYSEX)
			sysex_end(p, s);	/* F7, or any status, ends a SysEx */
		p->n = 0;
		p->skip = 0;
		if (b < 0xF0u) {
			p->status = b;
			return;
		}
		p->status = 0;		/* system messages cancel running status */
		switch (b) {
		case 0xF0: p->sxn = 0; break;
		case 0xF1:
		case 0xF3: p->skip = 1; break;
		case 0xF2: p->skip = 2; break;
		default:   break;
		}
		return;
	}
	if (p->sxn != NO_SYSEX) {
		if (p->sxn < sizeof(p->sx))
			p->sx[p->sxn] = b;
		if (p->sxn < 0xFEu)
			p->sxn++;
		return;
	}
	if (p->skip) {
		p->skip--;
		return;
	}
	if (!p->status)
		return;		/* data with no status: dropped */
	p->d[p->n++] = b;
	if (p->n < (((p->status & 0xE0u) == 0xC0u) ? 1u : 2u))	/* C0, D0: one data byte */
		return;
	p->n = 0;
	fm_synth_midi(s, p->status, p->d[0], p->d[1]);
}
