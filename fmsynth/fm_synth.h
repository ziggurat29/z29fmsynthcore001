/* Polyphonic 2-operator FM synth (portable, integer only, single-threaded).
 *
 * A MIDI-like front end on the OPL2 register core (fm_opl.h): 16 channels,
 * each with a program (patch); notes are allocated to the 9 OPL channels
 * (6 in rhythm mode) with stealing, and played by writing OPL registers, the
 * way a period AdLib driver would. Raw register access stays available
 * (s->opl) for register-dump playback.
 *
 * Not thread safe: call everything from the audio task (queue events to it).
 */
#ifndef FM_SYNTH_H
#define FM_SYNTH_H

#include <stdint.h>
#include <stdbool.h>
#include "fm_opl.h"
#include "fm_patch.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FM_VOICES FM_OPL_CHANNELS
#define FM_CHANNELS 16

/* rhythm-mode sounds (fm_synth_drum) */
enum { FM_DRUM_BD, FM_DRUM_SD, FM_DRUM_TOM, FM_DRUM_TC, FM_DRUM_HH, FM_DRUMS };

typedef struct {
	uint32_t age;		/* note-on order, for stealing */
	uint8_t chan, note;
	bool keyed;		/* key held (note-off not yet seen) */
} fm_voice_t;

typedef struct {
	fm_opl_t opl;
	fm_voice_t v[FM_VOICES];
	const fm_patch_t *prog[FM_CHANNELS];
	uint32_t age;
	uint16_t steals;
	uint8_t nvoices;	/* 9, or 6 in rhythm mode */
} fm_synth_t;

void fm_synth_init(fm_synth_t *s, uint32_t fs_q8);

/* channel program; NULL = built-in patch 0 */
void fm_synth_program(fm_synth_t *s, unsigned chan, const fm_patch_t *p);

/* note 0..127 (60 = middle C), velocity 1..127 (0 = note off) */
void fm_synth_note_on(fm_synth_t *s, unsigned chan, unsigned note, unsigned vel);
void fm_synth_note_off(fm_synth_t *s, unsigned chan, unsigned note);
void fm_synth_all_off(fm_synth_t *s);	/* release everything */
void fm_synth_silence(fm_synth_t *s);	/* cut everything now */

/* Rhythm mode on: OPL channels 6-8 become the 5 drums (built-in sounds),
 * leaving 6 melodic voices. Off: back to 9 voices. */
void fm_synth_rhythm(fm_synth_t *s, bool on);
/* hit a drum (FM_DRUM_*), velocity 1..127; no-op unless rhythm mode is on */
void fm_synth_drum(fm_synth_t *s, unsigned drum, unsigned vel);

unsigned fm_synth_active(const fm_synth_t *s);

/* Render n (<= FM_BLOCK_MAX) mono samples. */
static inline void fm_synth_render(fm_synth_t *s, int16_t *out, unsigned n)
{
	fm_opl_render(&s->opl, out, n);
}

/* Q8 Hz of a MIDI note (equal temperament, A4 = 440) */
uint32_t fm_note_freq_q8(unsigned note);

#ifdef __cplusplus
}
#endif

#endif /* FM_SYNTH_H */
