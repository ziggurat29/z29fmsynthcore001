/* Timed synth events, and a player that applies them while rendering
 * (portable).
 *
 * The file players (fm_smf.h, fm_dro.h) turn a file into a stream of events,
 * each with the frames to wait before it. fm_evplay_render() takes events
 * from any source (the player itself, or a queue filled by another task) and
 * applies them sample-accurately between rendered chunks. A source with no
 * event ready (an empty queue) is not waited for: the synth keeps rendering,
 * the next event comes late, and 'starved' counts it.
 */
#ifndef FM_EVPLAY_H
#define FM_EVPLAY_H

#include <stdint.h>
#include <stdbool.h>
#include "fm_synth.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
	FM_EV_MIDI,	/* a = status, b, c = data (fm_synth_midi) */
	FM_EV_OPL,	/* a = register, b = value, c = register bank (fm_opl_write) */
	FM_EV_RESET,	/* fm_synth_reset (GM System On / GS Reset) */
	FM_EV_ALL_OFF,	/* fm_synth_all_off (a loop jump) */
	FM_EV_END,	/* end of the song (after its wait) */
};

typedef struct {
	uint32_t wait;		/* frames before this event */
	uint8_t type, a, b, c;
} fm_ev_t;

/* next event into *ev; false: none ready now */
typedef bool (*fm_ev_pop_t)(void *ctx, fm_ev_t *ev);

typedef struct {
	fm_ev_t ev;		/* the next event (have) */
	bool have;
	bool ended;		/* FM_EV_END reached */
	uint32_t frames;	/* rendered before the end */
	uint32_t notes;		/* note-ons applied */
	uint32_t starved;	/* chunks rendered with no event ready */
} fm_evplay_t;

void fm_evplay_init(fm_evplay_t *p);

/* Apply due events and render n frames (mono, or stereo
 * pairs: fm_opl_stereo): with the MIDI synth s, or (s NULL) the OPL chip o
 * alone, which takes only FM_EV_OPL. After the end it keeps rendering
 * (release tails). */
void fm_evplay_render(fm_evplay_t *p, fm_synth_t *s, fm_opl_t *o, fm_ev_pop_t pop, void *ctx,
		int16_t *out, unsigned n);

/* Seek forward without sound: apply events (as fm_evplay_render would) and
 * count their waits, rendering nothing, until frame 'to' (p->frames) or the
 * end. At most max events per call, so a caller with a deadline can spread
 * a long skip over several calls. true: landed (or ended); false: call again
 * (the budget ran out, or the source had no event ready).
 *
 * As nothing renders, envelopes do not move: a note keyed and released
 * within the skip never sounds, and one still keyed where it lands starts
 * its attack when rendering resumes -- as if struck there. On landing,
 * release tails are cut (fm_opl_cut_released): a note released in the skip
 * (one with an instant attack is at full level by then) leaves no tail. */
bool fm_evplay_skip(fm_evplay_t *p, fm_synth_t *s, fm_opl_t *o, fm_ev_pop_t pop, void *ctx,
		uint32_t to, unsigned max);

#ifdef __cplusplus
}
#endif

#endif /* FM_EVPLAY_H */
