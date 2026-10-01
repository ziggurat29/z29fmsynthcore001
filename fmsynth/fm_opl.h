/* OPL2 (YM3812) register-level FM core (portable, integer only, single-threaded).
 *
 * Driven by OPL2 register writes, like the chip: 9 two-operator channels, or
 * 6 + 5 rhythm sounds (bass drum, snare, tom, top cymbal, hi-hat) when 0xBD
 * bit 5 is set. Rendered directly at the board's sample rate (the real chip
 * runs at 49716 Hz): pitches, envelope times and LFO rates follow the chip;
 * the output is "OPL-like", not bit-exact. Behaviour was checked against the
 * YM3812 manual and Nuked-OPL3 (used as a reference only, no code taken).
 *
 * Registers implemented: 0x01 (WSE), 0x08 (NTS), 0x20-0x35, 0x40-0x55,
 * 0x60-0x75, 0x80-0x95, 0xA0-0xA8, 0xB0-0xB8, 0xBD, 0xC0-0xC8, 0xE0-0xF5.
 * Timers (0x02-0x04) and CSM are ignored.
 */
#ifndef FM_OPL_H
#define FM_OPL_H

#include <stdint.h>
#include <stdbool.h>
#include "fm_env.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FM_OPL_CHANNELS 9
#define FM_OPL_CLOCK_HZ 49716u	/* chip sample rate: 3.579545 MHz / 72 */

#ifndef FM_BLOCK_MAX
#define FM_BLOCK_MAX 128	/* largest render() block */
#endif
#ifndef FM_EG_SUB
#define FM_EG_SUB 8		/* envelopes advance every FM_EG_SUB samples, interpolated */
#endif
#ifndef FM_MIX_SHIFT
#define FM_MIX_SHIFT 2		/* one full-level channel = -12 dBFS */
#endif

/* 0xBD rhythm key bits */
enum { FM_RHY_HH = 0x01, FM_RHY_TC = 0x02, FM_RHY_TOM = 0x04, FM_RHY_SD = 0x08, FM_RHY_BD = 0x10,
	FM_RHY_ON = 0x20 };

typedef struct {
	uint32_t phase;
	uint32_t inc;		/* from F-number, block and MULT (no vibrato) */
	fm_env_t env;
	uint16_t atten;		/* TL + KSL, 0.1875 dB units */
	uint16_t zmask, mmask, smask;	/* waveform as phase-bit masks: zero, mirror, sign */
	uint8_t key;		/* bit 0: channel key (0xB0), bit 1: rhythm key (0xBD) */
} fm_slot_t;

typedef struct {
	fm_slot_t op[2];	/* 0 modulator, 1 carrier */
	int32_t fb1, fb2;	/* last two modulator outputs (feedback) */
	uint16_t fnum;		/* 10 bits */
	uint8_t block;		/* 3 bits */
	uint8_t fb;		/* 0..7 */
	uint8_t cnt;		/* 0 FM, 1 additive */
} fm_chan_t;

typedef struct {
	uint32_t fs_q8;		/* output sample rate, Hz * 256 */
	uint32_t k_inc;		/* phase inc = (fnum << block) * 2 * MULT * k_inc >> 16 */
	uint32_t clk_q16;	/* chip samples per output sample, Q16 */
	uint32_t clk_frac;
	uint16_t trem_cnt;	/* chip samples, 0 .. 210 * 64 - 1 */
	uint16_t vib_cnt;	/* chip samples, 0 .. 8191 */
	uint32_t noise;		/* 23-bit LFSR (rhythm mode) */
	uint8_t reg[256];	/* last value written to each register */
	fm_chan_t ch[FM_OPL_CHANNELS];
	int32_t mix[FM_BLOCK_MAX];
	int32_t modbuf[FM_BLOCK_MAX];	/* modulator output, one channel at a time */
} fm_opl_t;

/* All registers 0, all channels silent. */
void fm_opl_init(fm_opl_t *o, uint32_t fs_q8);

void fm_opl_write(fm_opl_t *o, uint8_t reg, uint8_t val);

static inline uint8_t fm_opl_reg(const fm_opl_t *o, uint8_t reg)
{
	return o->reg[reg];
}

/* cut every envelope to silence now (registers unchanged) */
void fm_opl_silence(fm_opl_t *o);

/* channel still audible (its output operator(s) not finished) */
bool fm_opl_sounding(const fm_opl_t *o, unsigned ch);

/* Render n (<= FM_BLOCK_MAX) mono samples. */
void fm_opl_render(fm_opl_t *o, int16_t *out, unsigned n);

/* register offset of a channel's operator (0 mod, 1 car), for 0x20/0x40/0x60/0x80/0xE0 */
static inline uint8_t fm_opl_slot_off(unsigned ch, unsigned op)
{
	return (uint8_t)((ch / 3u) * 8u + ch % 3u + op * 3u);
}

/* block and F-number for a frequency (Q8 Hz), best resolution (F-number 512..1023) */
void fm_opl_freq_to_fnum(uint32_t freq_q8, unsigned *block, unsigned *fnum);

#ifdef __cplusplus
}
#endif

#endif /* FM_OPL_H */
