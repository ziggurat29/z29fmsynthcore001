/* Polyphonic 2-operator FM synth (portable, integer only, single-threaded).
 *
 * OPL2-flavoured: each voice is a modulator + carrier with OPL2 patch
 * semantics (fm_patch.h). MIDI-like front end: 16 channels, each with a
 * program (patch); notes are allocated to FM_VOICES voices with stealing.
 *
 * Not thread safe: call everything from the audio task (queue events to it).
 */
#ifndef FM_SYNTH_H
#define FM_SYNTH_H

#include <stdint.h>
#include <stdbool.h>
#include "fm_env.h"
#include "fm_patch.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef FM_VOICES
#define FM_VOICES 9		/* OPL2 melodic count */
#endif
#define FM_CHANNELS 16
#ifndef FM_BLOCK_MAX
#define FM_BLOCK_MAX 128	/* largest render() block */
#endif
#ifndef FM_EG_SUB
#define FM_EG_SUB 8		/* envelopes advance every FM_EG_SUB samples, interpolated */
#endif
#ifndef FM_MIX_SHIFT
#define FM_MIX_SHIFT 2		/* one full-level voice = -12 dBFS */
#endif

typedef struct {
	uint32_t phase;
	uint32_t inc;		/* note * multiple, without vibrato */
	fm_env_t env;
	uint16_t atten;		/* static: TL + KSL (+ velocity on carriers), 0.1875 dB */
	uint16_t zmask, mmask, smask;	/* waveform as phase-bit masks: zero, mirror, sign */
	uint8_t am, vib;	/* LFO enables */
} fm_slot_t;

typedef struct {
	fm_slot_t op[2];	/* 0 modulator, 1 carrier */
	int32_t fb1, fb2;	/* last two modulator outputs (feedback) */
	uint32_t age;		/* note-on order, for stealing */
	uint8_t fb;		/* 0..7 */
	uint8_t cnt;		/* 0 FM, 1 additive */
	uint8_t chan, note;
	bool keyed;		/* key held (note-off not yet seen) */
	bool active;		/* producing sound */
} fm_voice_t;

typedef struct {
	uint32_t fs_q8;
	fm_voice_t v[FM_VOICES];
	const fm_patch_t *prog[FM_CHANNELS];
	uint32_t age;
	uint32_t am_phase, vib_phase;	/* LFOs, 32-bit phase */
	uint32_t am_inc, vib_inc;	/* per sample */
	bool am_deep, vib_deep;		/* OPL2 0xBD bits 7/6 */
	uint16_t steals;
	int32_t mix[FM_BLOCK_MAX];
	int32_t modbuf[FM_BLOCK_MAX];	/* modulator output, one voice at a time */
} fm_synth_t;

void fm_synth_init(fm_synth_t *s, uint32_t fs_q8);

/* channel program; NULL = built-in patch 0 */
void fm_synth_program(fm_synth_t *s, unsigned chan, const fm_patch_t *p);

/* note 0..127 (60 = middle C), velocity 1..127 (0 = note off) */
void fm_synth_note_on(fm_synth_t *s, unsigned chan, unsigned note, unsigned vel);
void fm_synth_note_off(fm_synth_t *s, unsigned chan, unsigned note);
void fm_synth_all_off(fm_synth_t *s);	/* release everything */
void fm_synth_silence(fm_synth_t *s);	/* cut everything now */

unsigned fm_synth_active(const fm_synth_t *s);

/* Render n (<= FM_BLOCK_MAX) mono samples. */
void fm_synth_render(fm_synth_t *s, int16_t *out, unsigned n);

/* Q8 Hz of a MIDI note (equal temperament, A4 = 440) */
uint32_t fm_note_freq_q8(unsigned note);

#ifdef __cplusplus
}
#endif

#endif /* FM_SYNTH_H */
