/* Portable fixed-point FM operator -- see fm_op.h */
#include "fm_op.h"

/* inc = f * 2^32 / Fs, Fs = CLOCK/DIV  =>  inc = f_q8 * 2^24 * DIV / CLOCK.
 * 64-bit math; called at note-on, not per sample. */
uint32_t fm_phase_inc_q8(uint32_t freq_hz_q8)
{
	uint64_t num = ((uint64_t)freq_hz_q8 << 24) * FM_CLOCK_DIV;
	return (uint32_t)((num + FM_CLOCK_HZ / 2u) / FM_CLOCK_HZ);
}
