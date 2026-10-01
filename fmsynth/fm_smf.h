/* Standard MIDI File (.mid) player on the MIDI synth (portable).
 *
 * Walks an SMF image in memory (no copy): format 0 and 1 (tracks merged by
 * time) and 2 (tracks played one after another). Tempo changes, PPQ and
 * SMPTE time division. Events are applied sample-accurately between rendered
 * chunks, with the tick -> sample remainder carried so long songs don't drift.
 *
 * Channel messages go to fm_synth_midi(); a GM System On or GS Reset SysEx
 * resets the synth; other SysEx and meta events are skipped. Optional
 * looping: back to the first loop-start marker (CC111, or EMIDI CC116), else
 * to the start; an EMIDI loop end (CC117) jumps back at once.
 */
#ifndef FM_SMF_H
#define FM_SMF_H

#include <stdint.h>
#include <stdbool.h>
#include "fm_synth.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef FM_SMF_MAX_TRACKS
#define FM_SMF_MAX_TRACKS 16
#endif

enum {
	FM_SMF_OK = 0,
	FM_SMF_E_MAGIC = -1,	/* not an SMF */
	FM_SMF_E_FORMAT = -2,	/* format > 2, or no tracks */
	FM_SMF_E_TRACKS = -3,	/* more than FM_SMF_MAX_TRACKS */
	FM_SMF_E_SHORT = -4,	/* truncated header or track chunk */
};

typedef struct {
	uint32_t pos, end;	/* offsets in the image: next event (its status), track end */
	uint32_t tick;		/* absolute tick of the next event */
	uint8_t rs;		/* running status */
	uint8_t done;
} fm_smf_trk_t;

typedef struct {
	fm_smf_trk_t trk[FM_SMF_MAX_TRACKS];
	uint32_t tick;		/* now */
	uint32_t tempo;		/* us per quarter note */
	uint8_t cur;		/* format 2: track playing */
} fm_smf_state_t;

typedef struct {
	const uint8_t *img;
	uint32_t len;
	uint32_t fs_q8;
	uint16_t format, ntrk;
	uint32_t tick_num, tick_den;	/* us per tick = tick_num / tick_den (tempo for PPQ) */
	bool smpte;
	fm_smf_state_t st;
	fm_smf_state_t loop_st;	/* at the loop-start marker */
	bool have_loop;
	int loops;		/* loops left: -1 forever, 0 none */
	uint32_t wait;		/* frames until the next event */
	uint64_t us_frac;	/* remainders: us * tick_den, frames * 256e6 */
	uint64_t fr_frac;
	uint32_t frames;	/* rendered since the start (loops included) */
	uint32_t length_ms;	/* one pass, from open */
	uint32_t notes, skipped;	/* note-ons played; events not used */
	bool ended;
	bool moved;		/* time passed since the last loop jump (guards empty loops) */
} fm_smf_t;

/* Parse the header and track chunks of an SMF image; FM_SMF_OK or FM_SMF_E_*.
 * Scans the song once for its length. */
int fm_smf_open(fm_smf_t *m, const uint8_t *img, uint32_t len, uint32_t fs_q8);

/* loop count after the first pass: -1 forever, 0 (default) play once */
void fm_smf_loop(fm_smf_t *m, int count);

static inline bool fm_smf_done(const fm_smf_t *m)
{
	return m->ended && !m->wait;
}

/* Apply due events and render n (any count) mono samples. After the end it
 * keeps rendering the synth (release tails). */
void fm_smf_render(fm_smf_t *m, fm_synth_t *s, int16_t *out, unsigned n);

/* position in ms (from the start, loops included) */
uint32_t fm_smf_pos_ms(const fm_smf_t *m);

#ifdef __cplusplus
}
#endif

#endif /* FM_SMF_H */
