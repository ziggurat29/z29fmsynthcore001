/* Portable fixed-point FM operator (no HAL, no RTOS; builds on host too).
 *
 * Phase:       32-bit accumulator; top 10 bits index a 1024-step sine cycle.
 * Attenuation: 1/256-octave units (256 = -6.02 dB, i.e. half amplitude).
 * Output:      signed, full scale +/-FM_OP_FULL_SCALE (12 bits + sign).
 */
#ifndef FM_OP_H
#define FM_OP_H

#include <stdint.h>
#include "fm_tables.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FM_OP_FULL_SCALE  2048
#define FM_ATTEN_SILENT   (12u << 8)   /* >= this, output is 0 */

typedef struct {
	uint32_t phase;   /* accumulator */
	uint32_t inc;     /* per-sample phase increment */
	uint16_t atten;   /* static attenuation (volume/total level) */
} fm_op_t;

/* Phase increment for frequency freq_hz_q8 at sample rate fs_hz_q8, both in
 * Q8 Hz (Hz * 256). The sample rate is a runtime value supplied by the board
 * (e.g. 32000 << 8 for the WM8960, 9000000 = 35156.25 Hz for 72 MHz / 2048
 * PWM). Valid for freq < fs / 2. */
uint32_t fm_phase_inc(uint32_t freq_hz_q8, uint32_t fs_hz_q8);

/* sine lookup at 10-bit phase with extra attenuation -> signed amplitude */
static inline int32_t fm_sin_atten(uint32_t phase10, uint32_t atten)
{
	uint32_t q = phase10 & 0xFFu;
	if (phase10 & 0x100u)
		q = 0xFFu - q;                            /* mirror 2nd/4th quarter */
	uint32_t a = g_fm_logsin[q] + atten;
	if (a >= FM_ATTEN_SILENT)
		return 0;
	int32_t mag = (int32_t)(g_fm_exp[a & 0xFFu] >> (a >> 8));
	return (phase10 & 0x200u) ? -mag : mag;       /* 2nd half is negative */
}

/* OPL2 waveforms (WS register): 0 sine, 1 half sine (negative half silent),
 * 2 abs sine, 3 quarter sine (rising quarters only, "pulse sine") */
static inline int32_t fm_wave_atten(uint32_t phase10, uint32_t atten, unsigned wave)
{
	switch (wave & 3u) {
	case 1:
		if (phase10 & 0x200u)
			return 0;
		break;
	case 2:
		phase10 &= 0x1FFu;
		break;
	case 3:
		if (phase10 & 0x100u)
			return 0;
		phase10 &= 0xFFu;
		break;
	default:
		break;
	}
	return fm_sin_atten(phase10, atten);
}

/* advance one sample; pm = phase modulation in 10-bit phase units */
static inline int32_t fm_op_step(fm_op_t *op, int32_t pm)
{
	uint32_t p10 = (op->phase >> 22) + (uint32_t)pm;
	op->phase += op->inc;
	return fm_sin_atten(p10 & 0x3FFu, op->atten);
}

#ifdef __cplusplus
}
#endif

#endif /* FM_OP_H */
