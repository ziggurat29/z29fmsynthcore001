/* Timed event player -- see fm_evplay.h */
#include <string.h>
#include "fm_evplay.h"

void fm_evplay_init(fm_evplay_t *p)
{
	memset(p, 0, sizeof(*p));
}

static void apply(fm_evplay_t *p, fm_synth_t *s, fm_opl_t *o, const fm_ev_t *e)
{
	switch (e->type) {
	case FM_EV_MIDI:
		if (s) {
			fm_synth_midi(s, e->a, e->b, e->c);
			if ((e->a & 0xF0u) == 0x90u && e->c)
				p->notes++;
		}
		break;
	case FM_EV_OPL:
		fm_opl_write(o, (uint16_t)(e->c ? FM_OPL_BANK1 : 0u) | e->a, e->b);
		break;
	case FM_EV_RESET:
		if (s)
			fm_synth_reset(s);
		break;
	case FM_EV_ALL_OFF:
		if (s)
			fm_synth_all_off(s);
		break;
	case FM_EV_END:
		p->ended = true;
		break;
	default:
		break;
	}
}

bool fm_evplay_skip(fm_evplay_t *p, fm_synth_t *s, fm_opl_t *o, fm_ev_pop_t pop, void *ctx,
		uint32_t to, unsigned max)
{
	if (s)
		o = &s->opl;
	while (!p->ended && p->frames < to) {
		if (!max--)
			return false;
		if (!p->have) {
			if (!pop(ctx, &p->ev))
				return false;
			p->have = true;
		}
		if (p->ev.wait) {
			uint32_t k = to - p->frames;
			if (p->ev.wait < k)
				k = p->ev.wait;
			p->ev.wait -= k;
			p->frames += k;
			if (p->ev.wait)
				break;		/* landed between events */
		}
		p->have = false;
		apply(p, s, o, &p->ev);
	}
	fm_opl_cut_released(o);	/* what was released in the skip leaves no tail */
	return true;
}

void fm_evplay_render(fm_evplay_t *p, fm_synth_t *s, fm_opl_t *o, fm_ev_pop_t pop, void *ctx,
		int16_t *out, unsigned n)
{
	if (s)
		o = &s->opl;
	while (n) {
		unsigned k;

		while (!p->ended) {
			if (!p->have) {
				if (!pop(ctx, &p->ev)) {
					p->starved++;
					break;
				}
				p->have = true;
			}
			if (p->ev.wait)
				break;
			p->have = false;
			apply(p, s, o, &p->ev);
		}
		k = n < FM_BLOCK_MAX ? n : FM_BLOCK_MAX;
		if (p->have && p->ev.wait < k)
			k = p->ev.wait;		/* > 0 here: a due event was applied above */
		if (s)
			fm_synth_render(s, out, k);
		else
			fm_opl_render(o, out, k);
		if (p->have)
			p->ev.wait -= k;
		if (!p->ended)
			p->frames += k;
		if (p->have && !p->ev.wait && p->ev.type == FM_EV_END) {
			p->have = false;	/* done now, not at the next call */
			p->ended = true;
		}
		out += k * fm_opl_out_ch(o);	/* frames: 1 or 2 samples each */
		n -= k;
	}
}
